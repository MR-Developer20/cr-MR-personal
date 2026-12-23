#include <FreeInkUIDisplayTarget.h>
#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "Editor.h"
#include "Markdown.h"
#include "NameField.h"
#include "TextBuffer.h"
#include "TextLayout.h"
#include "Timer.h"
#include "Views.h"

using inkdeck::Editor;
using inkdeck::EditResult;
using inkdeck::Key;
using inkdeck::NameField;
using inkdeck::TextBuffer;
using inkdeck::Timer;

namespace {

// TextBuffer is 64 KiB: keep it off the test stack.
std::unique_ptr<TextBuffer> makeBuffer(const std::string& text = "") {
  auto buf = std::make_unique<TextBuffer>();
  EXPECT_TRUE(buf->assign(text.data(), text.size()));
  return buf;
}

std::vector<std::string> rows(const std::string& text, const uint16_t cols) {
  std::vector<std::string> out;
  inkdeck::forEachRow(text.data(), text.size(), cols, [&](size_t, const inkdeck::Row& row) {
    out.push_back(text.substr(row.start, row.end - row.start));
    return true;
  });
  return out;
}

Key chr(const char c) { return Key{Key::Code::Char, c, false}; }
Key code(const Key::Code c) { return Key{c, 0, false}; }
Key command(const char c) { return Key{Key::Code::Char, c, true}; }
Key shifted(const Key::Code c) { return Key{c, 0, false, true}; }

// "[" and "]" mark the selection, "|" the cursor when there is none.
std::string marked(const Editor& editor) {
  std::string text = editor.buffer().data();
  if (!editor.hasSelection()) return text.insert(editor.buffer().cursor(), "|");
  text.insert(editor.selectionEnd(), "]");
  return text.insert(editor.selectionStart(), "[");
}

void type(Editor& editor, const std::string& text) {
  for (const char c : text) editor.handle(c == '\n' ? code(Key::Code::Enter) : chr(c));
}

}  // namespace

TEST(InkDeckTextBuffer, InsertsAndDeletesWholeCodepoints) {
  auto buf = makeBuffer("caf\xC3\xA9");  // "café"
  buf->backspace();
  EXPECT_STREQ(buf->data(), "caf");
  buf->insert("\xC3\xA9", 2);
  buf->moveLeft();
  EXPECT_EQ(buf->cursor(), 3u);
  buf->deleteForward();
  EXPECT_STREQ(buf->data(), "caf");
  buf->setCursor(1);
  buf->insert('h');
  EXPECT_STREQ(buf->data(), "chaf");
}

TEST(InkDeckTextBuffer, CursorNeverSplitsACodepoint) {
  auto buf = makeBuffer("\xC3\xA9x");
  buf->setCursor(1);
  EXPECT_EQ(buf->cursor(), 0u);
  buf->moveRight();
  EXPECT_EQ(buf->cursor(), 2u);
}

TEST(InkDeckTextBuffer, RefusesTextLargerThanCapacity) {
  auto buf = std::make_unique<TextBuffer>();
  const std::string big(TextBuffer::kCapacity + 1, 'a');
  EXPECT_FALSE(buf->assign(big.data(), big.size()));
  ASSERT_TRUE(buf->assign(big.data(), TextBuffer::kCapacity));
  EXPECT_FALSE(buf->insert('b'));
  EXPECT_EQ(buf->size(), TextBuffer::kCapacity);
}

TEST(InkDeckTextBuffer, CountsWordsButNotMarkup) {
  auto buf = makeBuffer("# Title\n\n- one *two* three\n---\nwell-known 42");
  EXPECT_EQ(buf->wordCount(), 6u);
}

TEST(InkDeckLayout, WrapsAtSpacesAndBreaksLongWords) {
  EXPECT_EQ(rows("the quick brown fox", 10), (std::vector<std::string>{"the quick", "brown fox"}));
  EXPECT_EQ(rows("abcdefghijkl", 5), (std::vector<std::string>{"abcde", "fghij", "kl"}));
  EXPECT_EQ(rows("one\n\ntwo\n", 10), (std::vector<std::string>{"one", "", "two", ""}));
  EXPECT_EQ(rows("", 10), (std::vector<std::string>{""}));
  // A space exactly at the edge is the break itself.
  EXPECT_EQ(rows("abcde fgh", 5), (std::vector<std::string>{"abcde", "fgh"}));
}

TEST(InkDeckLayout, CountsCodepointsAsCells) {
  EXPECT_EQ(rows("\xC3\xA9\xC3\xA9\xC3\xA9", 2), (std::vector<std::string>{"\xC3\xA9\xC3\xA9", "\xC3\xA9"}));
}

TEST(InkDeckLayout, LocatesTheCursor) {
  const std::string text = "the quick brown fox\n";
  const auto at = [&](size_t offset) { return inkdeck::locate(text.data(), text.size(), 10, offset); };
  EXPECT_EQ(at(0).row, 0u);
  EXPECT_EQ(at(9).row, 0u);  // on the wrapping space: end of the first row
  EXPECT_EQ(at(9).col, 9u);
  EXPECT_EQ(at(10).row, 1u);  // "brown"
  EXPECT_EQ(at(10).col, 0u);
  EXPECT_EQ(at(19).row, 1u);  // before the final newline
  EXPECT_EQ(at(20).row, 2u);  // the empty last row
  EXPECT_EQ(inkdeck::rowCount(text.data(), text.size(), 10), 3u);
}

TEST(InkDeckMarkdown, ClassifiesLines) {
  const auto kind = [](const std::string& s) { return inkdeck::classifyLine(s.data(), s.size(), 0); };
  EXPECT_EQ(kind("## Plan").kind, inkdeck::LineKind::Heading);
  EXPECT_EQ(kind("## Plan").markerEnd, 3u);
  EXPECT_EQ(kind("#hashtag").kind, inkdeck::LineKind::Body);
  EXPECT_EQ(kind("> quote").kind, inkdeck::LineKind::Quote);
  EXPECT_EQ(kind("  - nested").kind, inkdeck::LineKind::ListItem);
  EXPECT_EQ(kind("  - nested").markerEnd, 4u);
  EXPECT_EQ(kind("12. twelve").kind, inkdeck::LineKind::ListItem);
  EXPECT_EQ(kind("```cpp").kind, inkdeck::LineKind::Fence);
  EXPECT_EQ(kind("-dash").kind, inkdeck::LineKind::Body);
}

TEST(InkDeckMarkdown, InlineUnderscoresInsideWordsAreText) {
  const std::string s = "snake_case _em_";
  EXPECT_FALSE(inkdeck::isInlineMarker(s.data(), s.size(), 5));
  EXPECT_TRUE(inkdeck::isInlineMarker(s.data(), s.size(), 11));
  EXPECT_TRUE(inkdeck::isInlineMarker(s.data(), s.size(), 14));
}

TEST(InkDeckMarkdown, ContinuesListsAndNumbers) {
  char out[16];
  const std::string bullet = "  - item";
  EXPECT_EQ(inkdeck::continuationMarker(bullet.data(), bullet.size(), 0, out, sizeof(out)), 4u);
  EXPECT_STREQ(out, "  - ");
  const std::string numbered = "9) nine";
  inkdeck::continuationMarker(numbered.data(), numbered.size(), 0, out, sizeof(out));
  EXPECT_STREQ(out, "10) ");
  const std::string body = "text";
  EXPECT_EQ(inkdeck::continuationMarker(body.data(), body.size(), 0, out, sizeof(out)), 0u);
}

TEST(InkDeckEditor, TypingContinuesAndEndsLists) {
  auto buf = makeBuffer();
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  type(editor, "- milk\neggs\n\n\nafter");  // the 2nd Enter drops the empty bullet
  EXPECT_STREQ(buf->data(), "- milk\n- eggs\n\nafter");
  EXPECT_TRUE(editor.dirty());
  editor.markSaved();
  EXPECT_FALSE(editor.dirty());
}

TEST(InkDeckEditor, VerticalMovesKeepTheColumn) {
  auto buf = makeBuffer("abcdefgh\nab\nabcdefgh");
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();  // cursor at the end: row 2, column 8
  editor.handle(code(Key::Code::Up));
  EXPECT_EQ(buf->cursor(), 11u);  // clamped to the end of "ab"
  editor.handle(code(Key::Code::Up));
  EXPECT_EQ(buf->cursor(), 8u);  // back to column 8
  editor.handle(code(Key::Code::Home));
  EXPECT_EQ(buf->cursor(), 0u);
  editor.handle(code(Key::Code::Up));
  EXPECT_EQ(buf->cursor(), 0u);
}

TEST(InkDeckEditor, ScrollsByHalfPages) {
  std::string text;
  for (int i = 0; i < 30; ++i) text += "line\n";
  auto buf = makeBuffer(text);
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();  // row 30, on the last visible row
  EXPECT_EQ(editor.topRow(), 21u);
  editor.handle(code(Key::Code::PageUp));  // row 20: above the page, jump half a page
  EXPECT_EQ(editor.topRow(), 15u);
}

TEST(InkDeckEditor, CommandsDoNotInsertText) {
  auto buf = makeBuffer("x");
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  EXPECT_EQ(editor.handle(command('s')), EditResult::Save);
  EXPECT_EQ(editor.handle(command('D')), EditResult::ViewChanged);
  EXPECT_TRUE(editor.focusMode());
  EXPECT_EQ(editor.handle(code(Key::Code::Escape)), EditResult::Close);
  EXPECT_STREQ(buf->data(), "x");
}

TEST(InkDeckTimer, CountsDownPausesAndFinishes) {
  Timer timer;
  timer.stepMinutes(-1);  // 25 -> 20
  EXPECT_EQ(timer.minutes(), 20u);
  char text[12];
  timer.format(0, text, sizeof(text));
  EXPECT_STREQ(text, "20:00");

  timer.startPause(1000);
  timer.format(1500, text, sizeof(text));
  EXPECT_STREQ(text, "20:00");  // rounds up during the first second
  timer.startPause(61000);      // pause after one minute
  timer.format(999999, text, sizeof(text));
  EXPECT_STREQ(text, "19:00");
  timer.startPause(100000);
  EXPECT_FALSE(timer.tick(100000 + 18 * 60000));
  EXPECT_TRUE(timer.tick(100000 + 19 * 60000));
  EXPECT_EQ(timer.state(), Timer::State::Finished);
  EXPECT_FALSE(timer.tick(100000 + 20 * 60000));  // reports once
  timer.startPause(0);
  EXPECT_EQ(timer.state(), Timer::State::Idle);
}

TEST(InkDeckTimer, StepsAndLimits) {
  Timer timer;
  for (int i = 0; i < 40; ++i) timer.stepMinutes(1);
  EXPECT_EQ(timer.minutes(), Timer::kMaxMinutes);
  for (int i = 0; i < 40; ++i) timer.stepMinutes(-1);
  EXPECT_EQ(timer.minutes(), Timer::kMinMinutes);
  timer.stepMinutes(1);
  EXPECT_EQ(timer.minutes(), 2u);
}

TEST(InkDeckTimer, StopwatchSurvivesMillisWrap) {
  Timer timer;
  timer.toggleMode();
  timer.startPause(0xFFFFF000u);
  char text[12];
  timer.format(0x00001000u + 60000u, text, sizeof(text));
  EXPECT_STREQ(text, "01:08");
  Timer::format(6000u * 1000u, false, text, sizeof(text));
  EXPECT_STREQ(text, "1:40");
}

namespace {

// X4 panel geometry: 800x480 native, 1 bit per pixel, set bit = white.
struct Panel {
  static constexpr int16_t kW = 800;
  static constexpr int16_t kH = 480;
  std::vector<uint8_t> fb = std::vector<uint8_t>(kW / 8 * kH, 0xFF);

  size_t inked() const {
    size_t n = 0;
    for (const uint8_t b : fb) n += static_cast<size_t>(__builtin_popcount(static_cast<uint8_t>(~b)));
    return n;
  }

  // Writes a PBM when INKDECK_PREVIEW_DIR is set, to look at the screens.
  void save(const char* name, const freeink::ui::DisplayTarget& target) const {
    const char* dir = std::getenv("INKDECK_PREVIEW_DIR");
    if (dir == nullptr) return;
    const freeink::ui::DeviceContext ctx = target.deviceContext();
    const std::string path = std::string(dir) + "/" + name + ".pbm";
    FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) return;
    std::fprintf(f, "P1\n%d %d\n", ctx.width, ctx.height);
    for (int y = 0; y < ctx.height; ++y) {
      for (int x = 0; x < ctx.width; ++x) {
        // Map logical to native the same way the target does.
        int nx = x, ny = y;
        if (ctx.orientation == freeink::ui::Orientation::Portrait) {
          nx = y;
          ny = kH - 1 - x;
        } else if (ctx.orientation == freeink::ui::Orientation::LandscapeClockwise) {
          nx = kW - 1 - x;
          ny = kH - 1 - y;
        }
        const bool white = fb[static_cast<size_t>(ny) * (kW / 8) + static_cast<size_t>(nx) / 8] & (0x80 >> (nx % 8));
        std::fputc(white ? '0' : '1', f);
      }
      std::fputc('\n', f);
    }
    std::fclose(f);
  }
};

inkdeck::views::Screen screenOf(const freeink::ui::DisplayTarget& target) {
  const freeink::ui::DeviceContext ctx = target.deviceContext();
  return inkdeck::views::Screen{ctx.width, ctx.height};
}

}  // namespace

TEST(InkDeckViews, EveryScreenDraws) {
  namespace views = inkdeck::views;
  using freeink::ui::Orientation;

  const auto render = [](const char* name, const Orientation orientation, const auto& draw) {
    Panel panel;
    freeink::ui::DisplayTarget target(panel.fb.data(), Panel::kW, Panel::kH, Panel::kW / 8, orientation);
    views::installFonts(target);
    draw(target, screenOf(target));
    panel.save(name, target);
    EXPECT_GT(panel.inked(), 500u) << name;
  };

  render("switcher", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    const views::MenuItem items[] = {{"Write", "Markdown notes"},
                                     {"Timer", "Countdown and stopwatch"},
                                     {"Keyboard", "Keychron K3 connected"},
                                     {"CrossPoint", "Switch to the reader"}};
    views::drawMenu(t, s, "InkDeck", "Battery 82%", items, 4, 0, views::Hints{{"", "Open", "Down", "Up"}});
  });

  render("timer", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    Timer timer;
    timer.startPause(0);
    views::drawTimer(t, s, timer, 4 * 60000 + 12000);
  });

  render("timer-idle", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    Timer timer;
    views::drawTimer(t, s, timer, 0);
  });

  render("timer-done", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    Timer timer;
    views::drawTimerFinished(t, s, timer);
  });

  render("notes", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    const char* names[] = {"Ideas.md", "Journal.md", "Note 1.md"};
    views::drawNoteList(t, s, "Notes", names, 3, 1, "Hold Confirm: options  -  No keyboard: notes are read only");
  });

  render("notes-folders", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    const char* names[] = {"Ideas/", "Talks/", "Journal.md", "Note 1.md"};
    views::drawNoteList(t, s, "Notes", names, 4, 3, "Enter open  -  Tab options  -  Esc back  -  Keychron K3");
  });

  render("note-options", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    const views::MenuItem items[] = {
        {"Rename", nullptr}, {"Move", nullptr}, {"Delete", nullptr}, {"New folder", nullptr}};
    views::drawMenu(t, s, "Options", "Journal.md", items, 4, 0, views::Hints{{"Back", "Select", "Down", "Up"}});
  });

  render("name-entry", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    NameField field;
    field.set("Morning  journal");
    views::drawNameEntry(t, s, "Rename", field, "That name is already taken", views::Hints{{"Cancel", "Save", "", ""}});
  });

  render("name-entry-long", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    NameField field;
    field.set(std::string(60, 'a') + " the end");
    views::drawNameEntry(t, s, "Rename", field, "", views::Hints{{"Cancel", "Save", "", ""}});
  });

  render("editor", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    auto buf = makeBuffer(
        "# A quiet morning\n\nThe screen holds only the words. Markdown stays plain text, so *emphasis* and "
        "`code` keep their marks, drawn in gray.\n\n## Today\n\n- Write the intro\n- Time a 25 minute sprint\n"
        "> Simplicity is the ultimate sophistication.\n\nThe cursor waits here");
    Editor editor(*buf);
    uint16_t cols = 0, rows = 0;
    views::editorGeometry(s, cols, rows);
    editor.setGeometry(cols, rows);
    editor.reset();
    editor.handle(command('w'));
    views::drawEditor(t, s, editor, views::EditorChrome{"A quiet morning.md", nullptr});
  });

  render("delete-note", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    const std::string body = std::string(97, 'w') + ".md\n\nThe note is removed from the SD card for good.";
    views::drawMessage(t, s, "Delete this note?", body.c_str(), views::Hints{{"Back", "Delete", "", ""}});
  });

  render("editor-selection", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    auto buf = makeBuffer("## Today\n\n- Write the *intro* first\n\nThen a sprint");
    Editor editor(*buf);
    uint16_t cols = 0, rows = 0;
    views::editorGeometry(s, cols, rows);
    editor.setGeometry(cols, rows);
    editor.reset();
    editor.handle(code(Key::Code::Home));
    editor.handle(code(Key::Code::Right));
    for (int i = 0; i < 2; ++i) editor.handle(shifted(Key::Code::Up));
    for (int i = 0; i < 9; ++i) editor.handle(shifted(Key::Code::Right));
    views::drawEditor(t, s, editor, views::EditorChrome{"Today.md", nullptr});
  });

  render("message", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) {
    views::drawMessage(t, s, "Switch to CrossPoint?",
                       "The other slot holds app0: 2.1.0.\n\nInkDeck stays installed. To come back, hold Up while "
                       "pressing Power, or use Settings in CrossPoint.",
                       views::Hints{{"Back", "Switch", "", ""}});
  });

  render("sleep", Orientation::LandscapeCounterClockwise, [](auto& t, views::Screen s) { views::drawSleep(t, s); });
}

TEST(InkDeckTextBuffer, LoadNormalizesLineEndings) {
  auto buf = std::make_unique<TextBuffer>();
  const std::string file("a\r\nb\0c", 6);
  ASSERT_TRUE(buf->load(file.size(), [&](char* dest, size_t n) {
    file.copy(dest, n);
    return n;
  }));
  EXPECT_STREQ(buf->data(), "a\nb c");
  EXPECT_EQ(buf->cursor(), 5u);
  EXPECT_FALSE(buf->load(10, [](char*, size_t) { return size_t{3}; }));
  EXPECT_EQ(buf->size(), 0u);
}

TEST(InkDeckEditor, UpDoesNotStickOnRowsBrokenInsideAWord) {
  // A 12-character word wrapped at 5 columns, cursor at column 5 below it.
  auto buf = makeBuffer("abcdefghijkl\nxxxxx");
  Editor editor(*buf);
  editor.setGeometry(5, 10);
  editor.reset();
  editor.handle(code(Key::Code::Up));  // "kl": clamped to its end
  editor.handle(code(Key::Code::Up));  // "fghij": must land on that row
  EXPECT_EQ(inkdeck::locate(buf->data(), buf->size(), 5, buf->cursor()).row, 1u);
  editor.handle(code(Key::Code::Up));
  EXPECT_EQ(inkdeck::locate(buf->data(), buf->size(), 5, buf->cursor()).row, 0u);
  editor.handle(code(Key::Code::End));
  EXPECT_EQ(buf->cursor(), 4u);  // stays on the first row
}

TEST(InkDeckEditor, MalformedUtf8DrawsWithoutOverrun) {
  // One lead byte followed by hundreds of continuation bytes is one "cell".
  std::string text = "a\xC3";
  text.append(400, '\x80');
  auto buf = makeBuffer(text);
  Editor editor(*buf);
  std::vector<uint8_t> fb(800 / 8 * 480, 0xFF);
  freeink::ui::DisplayTarget target(fb.data(), 800, 480, 100, freeink::ui::Orientation::LandscapeCounterClockwise);
  inkdeck::views::installFonts(target);
  uint16_t cols = 0, rows = 0;
  inkdeck::views::editorGeometry(inkdeck::views::Screen{800, 480}, cols, rows);
  editor.setGeometry(cols, rows);
  editor.reset();
  inkdeck::views::drawEditor(target, inkdeck::views::Screen{800, 480}, editor,
                             inkdeck::views::EditorChrome{"x.md", nullptr});
  SUCCEED();
}

TEST(InkDeckNameField, TypesEditsAndSubmits) {
  NameField field;
  field.set("caf\xC3\xA9");
  EXPECT_EQ(field.handle(code(Key::Code::Backspace)), NameField::Result::Changed);  // the whole "\xC3\xA9"
  field.handle(chr('e'));
  field.handle(code(Key::Code::Home));
  field.handle(chr('a'));
  field.handle(chr(' '));
  EXPECT_STREQ(field.text(), "a cafe");
  field.handle(code(Key::Code::Delete));
  EXPECT_STREQ(field.text(), "a afe");
  EXPECT_EQ(field.handle(code(Key::Code::Enter)), NameField::Result::Submit);
  EXPECT_EQ(field.handle(code(Key::Code::Escape)), NameField::Result::Cancel);
  field.handle(code(Key::Code::Home));
  EXPECT_EQ(field.handle(code(Key::Code::Backspace)), NameField::Result::None);
  EXPECT_EQ(field.handle(code(Key::Code::Left)), NameField::Result::None);
}

TEST(InkDeckNameField, KeepsNamesTheCardAccepts) {
  NameField field;
  field.set("");
  for (const char c : std::string(" .a/b\\c:d*e?f\"g<h>i|j. ")) field.handle(chr(c));
  EXPECT_EQ(field.cleaned(), "abcdefghij");
  EXPECT_EQ(field.handle(command('n')), NameField::Result::None);
  field.set("...");
  EXPECT_EQ(field.cleaned(), "");
}

TEST(InkDeckNameField, StopsAtItsLimitOnACodepointBoundary) {
  NameField field;
  field.set(std::string(NameField::kMaxLength - 1, 'a') + "\xC3\xA9");
  EXPECT_EQ(field.size(), NameField::kMaxLength - 1);
  EXPECT_EQ(field.handle(chr('b')), NameField::Result::Changed);
  EXPECT_EQ(field.handle(chr('b')), NameField::Result::None);
}

TEST(InkDeckEditor, ShiftSelectsAndMovingDropsTheSelection) {
  auto buf = makeBuffer("one two");
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  for (int i = 0; i < 3; ++i) editor.handle(shifted(Key::Code::Left));
  EXPECT_EQ(marked(editor), "one [two]");
  editor.handle(code(Key::Code::Left));
  EXPECT_EQ(marked(editor), "one |two");
  editor.handle(shifted(Key::Code::End));
  EXPECT_EQ(marked(editor), "one [two]");
  editor.handle(code(Key::Code::Right));
  EXPECT_EQ(marked(editor), "one two|");
  editor.handle(shifted(Key::Code::Left));
  editor.handle(shifted(Key::Code::Right));  // back where it started: nothing selected
  type(editor, "!?");
  EXPECT_EQ(marked(editor), "one two!?|");
  EXPECT_FALSE(editor.handle(shifted(Key::Code::Home)) == EditResult::Changed);
  editor.handle(code(Key::Code::PageDown));
  EXPECT_FALSE(editor.hasSelection());
}

TEST(InkDeckEditor, TypingAndDeletingReplaceTheSelection) {
  auto buf = makeBuffer("one");
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  editor.handle(shifted(Key::Code::Left));
  editor.handle(chr('x'));  // same length as before, still an edit
  EXPECT_EQ(marked(editor), "onx|");
  EXPECT_TRUE(editor.dirty());
  editor.handle(command('a'));
  EXPECT_EQ(marked(editor), "[onx]");
  editor.handle(code(Key::Code::Enter));
  EXPECT_EQ(marked(editor), "\n|");
  editor.handle(command('a'));
  EXPECT_EQ(editor.handle(code(Key::Code::Delete)), EditResult::Changed);
  EXPECT_EQ(marked(editor), "|");
}

TEST(InkDeckEditor, CopiesCutsAndPastesBetweenNotes) {
  auto buf = makeBuffer("one two");
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  EXPECT_EQ(editor.handle(command('v')), EditResult::None);  // nothing copied yet
  EXPECT_EQ(editor.handle(command('x')), EditResult::None);  // nothing selected
  for (int i = 0; i < 4; ++i) editor.handle(shifted(Key::Code::Left));
  EXPECT_EQ(editor.handle(command('c')), EditResult::None);
  EXPECT_FALSE(editor.dirty());
  EXPECT_EQ(marked(editor), "one[ two]");
  EXPECT_EQ(editor.handle(command('x')), EditResult::Changed);
  EXPECT_TRUE(editor.dirty());
  buf->assign("next", 4);
  editor.reset();
  editor.handle(command('v'));
  editor.handle(command('V'));
  EXPECT_EQ(marked(editor), "next two two|");
}

TEST(InkDeckEditor, ClipboardAndCapacityLimitsChangeNothing) {
  auto buf = makeBuffer(std::string(Editor::kClipCapacity + 1, 'a'));
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  editor.handle(command('a'));
  EXPECT_EQ(editor.handle(command('x')), EditResult::CopyTooLong);
  EXPECT_EQ(buf->size(), Editor::kClipCapacity + 1);
  editor.handle(shifted(Key::Code::Left));
  EXPECT_EQ(editor.handle(command('c')), EditResult::None);  // exactly the limit

  const std::string full(TextBuffer::kCapacity, 'b');
  buf->assign(full.data(), full.size());
  editor.reset();
  editor.handle(shifted(Key::Code::Left));
  EXPECT_EQ(editor.handle(command('v')), EditResult::Full);
  EXPECT_EQ(buf->size(), TextBuffer::kCapacity);
  EXPECT_EQ(buf->data()[TextBuffer::kCapacity - 1], 'b');
  EXPECT_EQ(editor.handle(command('b')), EditResult::Full);
  EXPECT_FALSE(editor.dirty());
}

TEST(InkDeckEditor, BoldAndItalicToggleOnTheirOwn) {
  auto buf = makeBuffer("a word ");
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  for (int i = 0; i < 6; ++i) editor.handle(shifted(Key::Code::Left));
  editor.handle(command('b'));
  EXPECT_EQ(marked(editor), "a **[word]** ");  // the spaces stay outside
  editor.handle(command('i'));
  EXPECT_EQ(marked(editor), "a ***[word]*** ");
  editor.handle(command('b'));
  EXPECT_EQ(marked(editor), "a *[word]* ");
  editor.handle(command('a'));
  editor.handle(code(Key::Code::Right));
  for (int i = 0; i < 7; ++i) editor.handle(shifted(Key::Code::Left));
  EXPECT_EQ(marked(editor), "a [*word* ]");  // stars inside the selection count too
  editor.handle(command('i'));
  EXPECT_EQ(marked(editor), "a [word] ");
}

TEST(InkDeckEditor, EmphasisWhileTyping) {
  auto buf = makeBuffer();
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  type(editor, "a ");
  editor.handle(command('b'));
  EXPECT_EQ(marked(editor), "a **|**");
  type(editor, "b");
  editor.handle(command('b'));  // at its end: step out
  type(editor, " c ");
  EXPECT_EQ(marked(editor), "a **b** c |");
  editor.handle(command('i'));
  editor.handle(command('i'));  // an empty pair goes away
  EXPECT_EQ(marked(editor), "a **b** c |");
}

TEST(InkDeckEditor, HeadingsSwitchAndToggle) {
  auto buf = makeBuffer("intro\nPlan");
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  editor.handle(command('2'));
  EXPECT_EQ(marked(editor), "intro\n## Plan|");
  editor.handle(command('3'));
  EXPECT_EQ(marked(editor), "intro\n### Plan|");
  editor.handle(command('3'));
  EXPECT_EQ(marked(editor), "intro\nPlan|");
  EXPECT_EQ(editor.handle(command('0')), EditResult::None);
  editor.handle(command('1'));
  editor.handle(code(Key::Code::Home));
  editor.handle(command('0'));
  EXPECT_EQ(marked(editor), "intro\n|Plan");
}

TEST(InkDeckEditor, LettingGoOfCtrlFirstDoesNotTypeOverTheSelection) {
  auto buf = makeBuffer("one");
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  editor.handle(command('a'));
  EXPECT_EQ(editor.handle(chr('a')), EditResult::None);  // A still down, Ctrl already up
  EXPECT_EQ(marked(editor), "[one]");
  editor.handle(command('c'));
  editor.handle(chr('c'));
  editor.handle(chr('c'));  // only the first one is a leftover
  EXPECT_EQ(marked(editor), "c|");
  editor.handle(command('b'));
  editor.handle(chr('b'));  // nothing selected: typing after Ctrl+B
  EXPECT_EQ(marked(editor), "c**b|**");
}

TEST(InkDeckEditor, EnterOverASelectionInAFullNoteIsSaved) {
  std::string text(TextBuffer::kCapacity, 'x');
  text.replace(text.size() - 5, 5, "\n- ab");
  auto buf = makeBuffer(text);
  Editor editor(*buf);
  editor.setGeometry(40, 10);
  editor.reset();
  editor.handle(shifted(Key::Code::Left));
  EXPECT_EQ(editor.handle(code(Key::Code::Enter)), EditResult::Full);  // no room for the "- "
  EXPECT_EQ(buf->size(), TextBuffer::kCapacity);
  EXPECT_TRUE(editor.dirty());
}
