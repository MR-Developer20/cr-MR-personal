#include "Views.h"

#include <FreeInkUIDisplayTarget.h>

#include <cstdio>
#include <cstring>

#include "Editor.h"
#include "Markdown.h"
#include "NameField.h"
#include "TextLayout.h"
#include "Timer.h"
#include "fonts/InkDigits132Font.h"
#include "fonts/InkText20Font.h"
#include "fonts/InkTextBold20Font.h"
#include "fonts/InkTitle34Font.h"
#include "fonts/InkUi16Font.h"
#include "fonts/InkUi22Font.h"

namespace inkdeck {
namespace views {

using freeink::ui::Color;
using freeink::ui::Paint;
using freeink::ui::Rect;
using freeink::ui::TextAlign;
using freeink::ui::TextStyle;

namespace {

constexpr int16_t kMargin = 32;
// The button hints stand in a column at the right edge, over the front buttons.
constexpr int16_t kHintWidth = 88;
constexpr int16_t kHintLength = 106;
// The editor's type: 12 px cells (IBM Plex Mono at 20 px) on a 32 px line.
constexpr int16_t kCell = 12;
constexpr int16_t kLine = 32;
constexpr uint16_t kMaxCols = 54;  // a comfortable measure for prose
constexpr int16_t kEditorTop = 36;
constexpr int16_t kEditorBottom = 44;

TextStyle style(const freeink::ui::FontId font, const Color color = Color::Black,
                const TextAlign align = TextAlign::Left) {
  TextStyle st;
  st.font = font;
  st.color = color;
  st.align = align;
  return st;
}

void label(DrawTarget& t, const int16_t x, const int16_t y, const int16_t w, const char* text, const TextStyle& st) {
  t.text(Rect{x, y, w, t.lineHeight(st.font)}, text, st);
}

// Width left of the hint column, less the margins.
int16_t contentWidth(const Screen s) { return static_cast<int16_t>(s.width - kHintWidth - 2 * kMargin); }

void drawHints(DrawTarget& t, const Screen s, const Hints& hints) {
  // CrossPoint's portrait hint positions (BaseTheme::drawButtonHints), turned
  // so the first button is at the bottom. The X3 panel is taller.
  static constexpr int16_t narrow[] = {25, 130, 245, 350};
  static constexpr int16_t wide[] = {38, 154, 268, 384};
  const int16_t* offsets = s.height >= 528 ? wide : narrow;
  const int16_t x = static_cast<int16_t>(s.width - kHintWidth);
  for (int i = 0; i < 4; ++i) {
    const char* text = hints.labels[i];
    if (text == nullptr || text[0] == '\0') continue;
    const Rect box{x, static_cast<int16_t>(s.height - offsets[i] - kHintLength), kHintWidth, kHintLength};
    t.stroke(box, Paint::solid(Color::Black), 1);
    t.text(
        Rect{x, static_cast<int16_t>(box.y + (kHintLength - t.lineHeight(Small)) / 2), kHintWidth, t.lineHeight(Small)},
        text, style(Small, Color::Black, TextAlign::Center));
  }
}

void drawTitle(DrawTarget& t, const Screen s, const char* title) {
  label(t, kMargin, 24, contentWidth(s), title, style(Title));
}

}  // namespace

void installFonts(freeink::ui::DisplayTarget& target) {
  using namespace freeink::ui;
  target.setFont(Small, kInkUi16Font);
  target.setFont(Body, kInkUi22Font);
  target.setFont(Title, kInkTitle34Font);
  target.setFont(Text, kInkText20Font);
  target.setFont(TextBold, kInkTextBold20Font);
  target.setFont(Digits, kInkDigits132Font);
}

void drawMenu(DrawTarget& t, const Screen s, const char* title, const char* status, const MenuItem* items,
              const size_t count, const size_t selected, const Hints& hints) {
  drawTitle(t, s, title);
  if (status != nullptr && status[0] != '\0') {
    label(t, kMargin, 72, contentWidth(s), status, style(Small));
  }

  constexpr int16_t top = 108;
  constexpr int16_t itemHeight = 88;
  const int16_t width = contentWidth(s);
  const size_t visible = static_cast<size_t>((s.height - top) / itemHeight);
  const size_t first = visible > 0 && selected >= visible ? selected - visible + 1 : 0;

  for (size_t i = first; i < count && i < first + visible; ++i) {
    const int16_t y = static_cast<int16_t>(top + static_cast<int16_t>(i - first) * itemHeight);
    const bool chosen = i == selected;
    const Rect box{kMargin, y, width, static_cast<int16_t>(itemHeight - 12)};
    if (chosen) t.fill(box, Paint::solid(Color::Black), 6);
    const bool hasDetail = items[i].detail != nullptr && items[i].detail[0] != '\0';
    const int16_t textY = static_cast<int16_t>(y + (hasDetail ? 8 : (box.height - t.lineHeight(Body)) / 2));
    label(t, kMargin + 20, textY, static_cast<int16_t>(width - 40), items[i].title,
          style(Body, chosen ? Color::White : Color::Black));
    if (hasDetail) {
      label(t, kMargin + 20, static_cast<int16_t>(textY + t.lineHeight(Body) + 4), static_cast<int16_t>(width - 40),
            items[i].detail, style(Small, chosen ? Color::White : Color::Black));
    }
  }
  drawHints(t, s, hints);
}

void drawMessage(DrawTarget& t, const Screen s, const char* title, const char* body, const Hints& hints) {
  drawTitle(t, s, title);
  TextStyle st = style(Body);
  st.maxLines = 12;
  const int16_t top = 96;
  // The target centers text in its rect: size the rect to the text to keep it at the top.
  const int16_t width = contentWidth(s);
  const freeink::ui::Size size = freeink::ui::measureWrappedText(t, body, st, width);
  const int16_t height = size.height < s.height - top - 24 ? size.height : static_cast<int16_t>(s.height - top - 24);
  t.text(Rect{kMargin, top, width, height}, body, st);
  drawHints(t, s, hints);
}

void drawTimer(DrawTarget& t, const Screen s, const Timer& timer, const uint32_t nowMs) {
  const bool countdown = timer.mode() == Timer::Mode::Countdown;

  // Mode tabs: the active one is underlined.
  const int16_t tabY = 24;
  const int16_t width = static_cast<int16_t>(s.width - kHintWidth);
  const char* names[2] = {"Timer", "Stopwatch"};
  int16_t x = kMargin;
  for (int i = 0; i < 2; ++i) {
    const bool active = (i == 0) == countdown;
    const int16_t w = t.measureText(Body, names[i], style(Body)).width;
    label(t, x, tabY, static_cast<int16_t>(w + 4), names[i], style(Body, active ? Color::Black : Color::DarkGray));
    if (active) {
      const int16_t underline = static_cast<int16_t>(tabY + t.lineHeight(Body) + 4);
      t.fill(Rect{x, underline, w, 3}, Paint::solid(Color::Black));
    }
    x = static_cast<int16_t>(x + w + 32);
  }

  char digits[12];
  timer.format(nowMs, digits, sizeof(digits));
  const int16_t digitsHeight = t.lineHeight(Digits);
  const int16_t digitsY = static_cast<int16_t>((s.height - digitsHeight) / 2 - 8);
  label(t, 0, digitsY, width, digits, style(Digits, Color::Black, TextAlign::Center));

  const char* state = "";
  switch (timer.state()) {
    case Timer::State::Running:
      state = countdown ? "Running" : "Counting";
      break;
    case Timer::State::Paused:
      state = "Paused";
      break;
    case Timer::State::Idle:
      state = countdown ? "- / + set the minutes" : "";
      break;
    case Timer::State::Finished:
      break;
  }
  label(t, 0, static_cast<int16_t>(digitsY + digitsHeight + 8), width, state,
        style(Small, Color::Black, TextAlign::Center));

  const bool idle = timer.state() == Timer::State::Idle;
  const bool running = timer.state() == Timer::State::Running;
  if (idle) {
    label(t, 0, static_cast<int16_t>(s.height - 44), width, "Side buttons: timer or stopwatch",
          style(Small, Color::Black, TextAlign::Center));
  }
  // The labels show the step Timer::stepMinutes takes from here, none at the limits.
  const uint32_t minutes = timer.minutes();
  const bool setting = idle && countdown;
  const char* down = !setting || minutes <= Timer::kMinMinutes ? "" : (minutes <= 10 ? "-1" : "-5");
  const char* up = !setting || minutes >= Timer::kMaxMinutes ? "" : (minutes < 10 ? "+1" : "+5");
  const Hints hints{{idle ? "Home" : "Reset", running ? "Pause" : (idle ? "Start" : "Resume"), down, up}};
  drawHints(t, s, hints);
}

void drawTimerFinished(DrawTarget& t, const Screen s, const Timer& timer) {
  t.fill(Rect{0, 0, s.width, s.height}, Paint::solid(Color::Black));
  const int16_t y = static_cast<int16_t>(s.height / 2 - 70);
  label(t, 0, y, s.width, "Time's up", style(Title, Color::White, TextAlign::Center));
  char text[32];
  snprintf(text, sizeof(text), "%lu minute%s", static_cast<unsigned long>(timer.minutes()),
           timer.minutes() == 1 ? "" : "s");
  label(t, 0, static_cast<int16_t>(y + 60), s.width, text, style(Body, Color::White, TextAlign::Center));
  label(t, 0, static_cast<int16_t>(s.height - 60), s.width, "Press any button",
        style(Small, Color::White, TextAlign::Center));
}

void drawNoteList(DrawTarget& t, const Screen s, const char* title, const char* const* names, const size_t count,
                  const size_t selected, const char* footer) {
  label(t, kMargin + 16, 24, static_cast<int16_t>(s.width - 2 * kMargin), title, style(Title));
  constexpr int16_t top = 92;
  constexpr int16_t rowHeight = 40;
  const int16_t width = static_cast<int16_t>(s.width - 2 * kMargin);
  const size_t visible = static_cast<size_t>((s.height - top - 48) / rowHeight);
  const size_t first = visible > 0 && selected >= visible ? selected - visible + 1 : 0;
  for (size_t i = first; i < count + 1 && i < first + visible; ++i) {
    const int16_t y = static_cast<int16_t>(top + static_cast<int16_t>(i - first) * rowHeight);
    const bool chosen = i == selected;
    if (chosen) t.fill(Rect{kMargin, y, width, static_cast<int16_t>(rowHeight - 4)}, Paint::solid(Color::Black), 4);
    const char* name = i == 0 ? "+ New note" : names[i - 1];
    label(t, kMargin + 16, static_cast<int16_t>(y + (rowHeight - 4 - t.lineHeight(Body)) / 2),
          static_cast<int16_t>(width - 32), name, style(Body, chosen ? Color::White : Color::Black));
  }
  if (footer != nullptr) {
    label(t, kMargin + 16, static_cast<int16_t>(s.height - 36), static_cast<int16_t>(width - 32), footer, style(Small));
  }
}

void drawNameEntry(DrawTarget& t, const Screen s, const char* title, const NameField& field, const char* status,
                   const Hints& hints) {
  drawTitle(t, s, title);
  const Rect box{kMargin, 108, contentWidth(s), 52};
  t.stroke(box, Paint::solid(Color::Black), 2);

  // One character per cell, scrolled so the cursor stays in the box.
  const char* text = field.text();
  const int16_t left = static_cast<int16_t>(box.x + 14);
  const size_t cols = static_cast<size_t>((box.width - 28) / kCell);
  const size_t cursorCol = countCodepoints(text, 0, field.cursor());
  const size_t firstCol = cursorCol > cols ? cursorCol - cols : 0;
  const int16_t y = static_cast<int16_t>(box.y + (box.height - t.lineHeight(Text)) / 2);
  size_t i = offsetForColumn(text, 0, field.size(), firstCol);
  for (size_t col = 0; col < cols && i < field.size(); ++col) {
    char cell[5];
    size_t n = 0;
    do {
      if (n + 1 < sizeof(cell)) cell[n++] = text[i];
      ++i;
    } while (i < field.size() && isContinuation(text[i]));
    cell[n] = '\0';
    label(t, static_cast<int16_t>(left + col * kCell), y, 2 * kCell, cell, style(Text));
  }
  const int16_t cursorX = static_cast<int16_t>(left + (cursorCol - firstCol) * kCell - 1);
  t.fill(Rect{cursorX, static_cast<int16_t>(box.y + 10), 2, static_cast<int16_t>(box.height - 20)},
         Paint::solid(Color::Black));

  label(t, kMargin, static_cast<int16_t>(box.y + box.height + 20), contentWidth(s), status, style(Small));
  drawHints(t, s, hints);
}

void editorGeometry(const Screen s, uint16_t& cols, uint16_t& rows) {
  const int fit = (s.width - 2 * 64) / kCell;
  cols = static_cast<uint16_t>(fit < 1 ? 1 : (fit > kMaxCols ? kMaxCols : fit));
  const int lines = (s.height - kEditorTop - kEditorBottom) / kLine;
  rows = static_cast<uint16_t>(lines < 1 ? 1 : lines);
}

void drawEditor(DrawTarget& t, const Screen s, const Editor& editor, const EditorChrome& chrome) {
  const TextBuffer& buf = editor.buffer();
  const char* text = buf.data();
  const size_t len = buf.size();
  const uint16_t cols = editor.cols();
  const int16_t left = static_cast<int16_t>((s.width - cols * kCell) / 2);
  const int16_t glyphTop = static_cast<int16_t>((kLine - t.lineHeight(Text)) / 2);

  const size_t cursor = buf.cursor();
  size_t cursorLine = cursor;
  while (cursorLine > 0 && text[cursorLine - 1] != '\n') --cursorLine;
  const CursorPos cursorPos = locate(text, len, cols, cursor);

  size_t infoLine = SIZE_MAX;
  LineInfo info;
  char run[4 * kMaxCols + 1];

  forEachRow(text, len, cols, [&](const size_t index, const Row& row) {
    if (index < editor.topRow()) return true;
    const size_t visibleRow = index - editor.topRow();
    if (visibleRow >= editor.rows()) return false;
    const int16_t y = static_cast<int16_t>(kEditorTop + visibleRow * kLine);

    if (row.lineStart != infoLine) {
      info = classifyLine(text, len, row.lineStart);
      infoLine = row.lineStart;
    }
    const bool dimmed = editor.focusMode() && row.lineStart != cursorLine;
    const freeink::ui::FontId font = info.kind == LineKind::Heading ? TextBold : Text;

    // Selected cells are drawn white on black; a selected line end shows as one
    // more cell, so empty lines in the selection are visible too.
    const bool selecting = editor.hasSelection();
    const size_t selFrom = editor.selectionStart();
    const size_t selTo = editor.selectionEnd();
    const bool lineEndSelected = selFrom <= row.end && selTo > row.end && row.end < len && text[row.end] == '\n';
    const size_t from = selFrom > row.start ? selFrom : row.start;
    const size_t to = selTo < row.end ? selTo : row.end;
    if (selecting && (from < to || lineEndSelected)) {
      const size_t firstCol = countCodepoints(text, row.start, from);
      const size_t cells = (from < to ? countCodepoints(text, from, to) : 0) + (lineEndSelected ? 1 : 0);
      t.fill(Rect{static_cast<int16_t>(left + firstCol * kCell), y, static_cast<int16_t>(cells * kCell), kLine},
             Paint::solid(Color::Black));
    }

    // Draw runs of same-colored, non-space characters at their cell, so
    // spacing is exact and no layout pass can collapse spaces.
    size_t i = row.start;
    size_t col = 0;
    while (i < row.end) {
      if (text[i] == ' ') {
        ++i;
        ++col;
        continue;
      }
      const auto colorAt = [&](const size_t at) {
        if (selecting && at >= selFrom && at < selTo) return Color::White;
        const bool markup = info.kind == LineKind::Fence || (at >= row.lineStart && at < info.markerEnd) ||
                            isInlineMarker(text, len, at);
        return dimmed || markup ? Color::LightGray : Color::Black;
      };
      const Color color = colorAt(i);
      const size_t startCol = col;
      size_t n = 0;
      while (i < row.end && text[i] != ' ' && colorAt(i) == color && n + 4 < sizeof(run)) {
        // At most 4 bytes per cell, so malformed UTF-8 cannot overrun `run`.
        size_t bytes = 0;
        do {
          if (bytes++ < 4) run[n++] = text[i];
          ++i;
        } while (i < row.end && isContinuation(text[i]));
        ++col;
      }
      run[n] = '\0';
      const int16_t x = static_cast<int16_t>(left + startCol * kCell);
      t.text(Rect{x, static_cast<int16_t>(y + glyphTop), static_cast<int16_t>(s.width - x), t.lineHeight(Text)}, run,
             style(font, color));
    }

    if (index == cursorPos.row) {
      const int16_t x = static_cast<int16_t>(left + cursorPos.col * kCell - 1);
      t.fill(Rect{x, static_cast<int16_t>(y + 3), 2, static_cast<int16_t>(kLine - 6)}, Paint::solid(Color::Black));
    }
    return true;
  });

  char line[96];
  const char* footer = chrome.status;
  if (footer == nullptr && editor.showStats()) {
    const size_t words = buf.wordCount();
    // The count first: a long folder and file name is cut off at its end.
    snprintf(line, sizeof(line), "%lu word%s  -  %s", static_cast<unsigned long>(words), words == 1 ? "" : "s",
             chrome.fileName ? chrome.fileName : "");
    footer = line;
  }
  if (footer != nullptr) {
    label(t, left, static_cast<int16_t>(s.height - 30), static_cast<int16_t>(cols * kCell), footer, style(Small));
  }
}

void drawSleep(DrawTarget& t, const Screen s) {
  label(t, 0, static_cast<int16_t>(s.height / 2 - 40), s.width, "InkDeck",
        style(Title, Color::Black, TextAlign::Center));
  label(t, 0, static_cast<int16_t>(s.height / 2 + 16), s.width, "Press the power button to wake",
        style(Small, Color::Black, TextAlign::Center));
}

}  // namespace views
}  // namespace inkdeck
