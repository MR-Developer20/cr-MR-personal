#include <TodoEditor.h>
#include <TodoList.h>
#include <gtest/gtest.h>

#include <string>

namespace {

using todo::Editor;
using todo::Key;
using Action = Editor::Action;
using Mode = Editor::Mode;

Action type(Editor& editor, const std::string& text) {
  Action last = Action::None;
  for (const char c : text) last = editor.handle(Key::Character, c, true);
  return last;
}

}  // namespace

TEST(TodoEditorTest, ReadsKeysFromHidUsages) {
  EXPECT_EQ(todo::keyFor(0x28, 0, 0), Key::Enter);
  EXPECT_EQ(todo::keyFor(0x58, 0, 0), Key::Enter);
  EXPECT_EQ(todo::keyFor(0x4F, 0, 0), Key::Right);
  EXPECT_EQ(todo::keyFor(0x04, 0, 'a'), Key::Character);
  EXPECT_EQ(todo::keyFor(0x04, 0x02, 'A'), Key::Character) << "left Shift";
  EXPECT_EQ(todo::keyFor(0x04, 0x20, 'A'), Key::Character) << "right Shift";
  EXPECT_EQ(todo::keyFor(0x04, 0x01, 'a'), Key::None) << "Ctrl+A is not text";
  EXPECT_EQ(todo::keyFor(0x04, 0x40, 'a'), Key::None) << "AltGr is not on a US layout";
  EXPECT_EQ(todo::keyFor(0xE9, 0, 0), Key::None);
}

TEST(TodoEditorTest, TypingStartsANewItemAndEnterSavesIt) {
  Editor editor;
  EXPECT_EQ(type(editor, "Buy milk "), Action::Redraw);
  EXPECT_EQ(editor.mode(), Mode::NewItem);
  EXPECT_EQ(editor.handle(Key::Enter, 0, true), Action::Save);
  EXPECT_EQ(editor.text(), "Buy milk");
  // The screen stores it and asks for the next one.
  editor.beginNew();
  EXPECT_EQ(editor.mode(), Mode::NewItem);
  EXPECT_EQ(editor.display(), "|");
}

TEST(TodoEditorTest, EnterOnAnEmptyNewItemStops) {
  Editor editor;
  editor.beginNew();
  type(editor, "  ");
  EXPECT_EQ(editor.handle(Key::Enter, 0, true), Action::Redraw);
  EXPECT_EQ(editor.mode(), Mode::Browse);
}

TEST(TodoEditorTest, EnterSavesAnEditAndLeavesAnEmptyOneAlone) {
  Editor editor;
  editor.beginEdit("Call Ana");
  EXPECT_EQ(editor.mode(), Mode::EditItem);
  type(editor, "!");
  EXPECT_EQ(editor.handle(Key::Enter, 0, true), Action::Save);
  EXPECT_EQ(editor.text(), "Call Ana!");

  editor.beginEdit("x");
  editor.handle(Key::Backspace, 0, true);
  EXPECT_EQ(editor.handle(Key::Enter, 0, true), Action::Redraw);
  EXPECT_EQ(editor.mode(), Mode::Browse);
}

TEST(TodoEditorTest, KeysOnTheList) {
  Editor editor;
  EXPECT_EQ(editor.handle(Key::Enter, 0, true), Action::Toggle);
  EXPECT_EQ(editor.handle(Key::Right, 0, true), Action::EditSelected);
  EXPECT_EQ(editor.handle(Key::Up, 0, true), Action::SelectPrevious);
  EXPECT_EQ(editor.handle(Key::Down, 0, true), Action::SelectNext);
  EXPECT_EQ(editor.handle(Key::Escape, 0, true), Action::Leave);
  EXPECT_EQ(editor.handle(Key::Character, ' ', true), Action::None);
  EXPECT_EQ(editor.handle(Key::Character, 'a', false), Action::ListFull);
  EXPECT_EQ(editor.mode(), Mode::Browse);
}

TEST(TodoEditorTest, EscapeDropsTheText) {
  Editor editor;
  type(editor, "abc");
  EXPECT_EQ(editor.handle(Key::Escape, 0, true), Action::Redraw);
  EXPECT_FALSE(editor.editing());
  EXPECT_EQ(editor.text(), "");
}

TEST(TodoEditorTest, MovesAndDeletesWholeCharacters) {
  Editor editor;
  editor.beginEdit("Café ☕");
  editor.handle(Key::Left, 0, true);
  EXPECT_EQ(editor.display(), "Café |☕");
  editor.handle(Key::Left, 0, true);
  editor.handle(Key::Backspace, 0, true);
  EXPECT_EQ(editor.display(), "Caf| ☕");
  type(editor, "e");
  editor.handle(Key::Right, 0, true);
  editor.handle(Key::Delete, 0, true);
  EXPECT_EQ(editor.display(), "Cafe |");
  editor.handle(Key::Delete, 0, true);
  editor.handle(Key::Home, 0, true);
  editor.handle(Key::Backspace, 0, true);
  EXPECT_EQ(editor.display(), "|Cafe ");
  editor.handle(Key::End, 0, true);
  EXPECT_EQ(editor.display(), "Cafe |");
}

TEST(TodoEditorTest, StopsAtTheLongestText) {
  Editor editor;
  type(editor, std::string(todo::MAX_TEXT_BYTES + 5, 'x'));
  EXPECT_EQ(editor.text().size(), todo::MAX_TEXT_BYTES);
}
