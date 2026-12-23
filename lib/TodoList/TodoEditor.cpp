#include "TodoEditor.h"

#include <Utf8.h>

#include <algorithm>

#include "TodoList.h"

namespace todo {

namespace {
// HID modifier bits: Shift is 0x02 and 0x20, the rest is Ctrl, Alt and GUI on both sides.
constexpr uint8_t SHORTCUT_MODS = 0xDD;

bool isContinuation(const char c) { return (static_cast<uint8_t>(c) & 0xC0) == 0x80; }

size_t previousBoundary(const std::string& text, size_t at) {
  if (at == 0) return 0;
  do {
    --at;
  } while (at > 0 && isContinuation(text[at]));
  return at;
}

size_t nextBoundary(const std::string& text, size_t at) {
  if (at >= text.size()) return text.size();
  do {
    ++at;
  } while (at < text.size() && isContinuation(text[at]));
  return at;
}
}  // namespace

std::string_view trimmed(const std::string_view text) {
  const size_t first = text.find_first_not_of(' ');
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(' ') - first + 1);
}

Key keyFor(const uint8_t usage, const uint8_t mods, const char ch) {
  switch (usage) {
    case 0x28:
    case 0x58:  // keypad
      return Key::Enter;
    case 0x29:
      return Key::Escape;
    case 0x2A:
      return Key::Backspace;
    case 0x4A:
      return Key::Home;
    case 0x4B:
      return Key::PageUp;
    case 0x4C:
      return Key::Delete;
    case 0x4D:
      return Key::End;
    case 0x4E:
      return Key::PageDown;
    case 0x4F:
      return Key::Right;
    case 0x50:
      return Key::Left;
    case 0x51:
      return Key::Down;
    case 0x52:
      return Key::Up;
    default:
      break;
  }
  return ch >= ' ' && ch <= '~' && (mods & SHORTCUT_MODS) == 0 ? Key::Character : Key::None;
}

Editor::Action Editor::handle(const Key key, const char ch, const bool canAdd) {
  return editing() ? edit(key, ch) : browse(key, ch, canAdd);
}

Editor::Action Editor::browse(const Key key, const char ch, const bool canAdd) {
  switch (key) {
    case Key::Character:
      if (ch == ' ') return Action::None;
      if (!canAdd) return Action::ListFull;
      beginNew();
      return edit(key, ch);
    case Key::Enter:
      return Action::Toggle;
    case Key::Right:
      return Action::EditSelected;
    case Key::Up:
      return Action::SelectPrevious;
    case Key::Down:
      return Action::SelectNext;
    case Key::PageUp:
      return Action::PagePrevious;
    case Key::PageDown:
      return Action::PageNext;
    case Key::Escape:
      return Action::Leave;
    case Key::None:
    case Key::Backspace:
    case Key::Delete:
    case Key::Left:
    case Key::Home:
    case Key::End:
      break;
  }
  return Action::None;
}

Editor::Action Editor::edit(const Key key, const char ch) {
  switch (key) {
    case Key::Character:
      if (text_.size() >= MAX_TEXT_BYTES) return Action::None;
      text_.insert(cursor_, 1, ch);
      ++cursor_;
      return Action::Redraw;
    case Key::Enter:
      if (!text().empty()) return Action::Save;
      close();
      return Action::Redraw;
    case Key::Escape:
      close();
      return Action::Redraw;
    case Key::Backspace: {
      const size_t from = previousBoundary(text_, cursor_);
      text_.erase(from, cursor_ - from);
      cursor_ = from;
      return Action::Redraw;
    }
    case Key::Delete:
      text_.erase(cursor_, nextBoundary(text_, cursor_) - cursor_);
      return Action::Redraw;
    case Key::Left:
      cursor_ = previousBoundary(text_, cursor_);
      return Action::Redraw;
    case Key::Right:
      cursor_ = nextBoundary(text_, cursor_);
      return Action::Redraw;
    case Key::Home:
      cursor_ = 0;
      return Action::Redraw;
    case Key::End:
      cursor_ = text_.size();
      return Action::Redraw;
    case Key::None:
    case Key::Up:
    case Key::Down:
    case Key::PageUp:
    case Key::PageDown:
      break;
  }
  return Action::None;
}

void Editor::beginNew() {
  text_.clear();
  cursor_ = 0;
  mode_ = Mode::NewItem;
}

void Editor::beginEdit(const std::string_view text) {
  text_.assign(text);
  cursor_ = text_.size();
  mode_ = Mode::EditItem;
}

void Editor::close() {
  text_.clear();
  cursor_ = 0;
  mode_ = Mode::Browse;
}

std::string Editor::display() const {
  std::string shown;
  shown.reserve(text_.size() + 1);
  shown.append(text_, 0, cursor_);
  shown.push_back('|');
  shown.append(text_, cursor_);
  return shown;
}

}  // namespace todo
