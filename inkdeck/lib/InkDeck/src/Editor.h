#pragma once

#include <cstddef>
#include <cstdint>

#include "TextBuffer.h"

namespace inkdeck {

// A key press from the Bluetooth keyboard, already decoded.
struct Key {
  enum class Code : uint8_t {
    Char,
    Enter,
    Backspace,
    Tab,
    Escape,
    Delete,
    Left,
    Right,
    Up,
    Down,
    Home,
    End,
    PageUp,
    PageDown,
  };
  Code code = Code::Char;
  char ch = 0;           // for Code::Char: printable ASCII
  bool command = false;  // Ctrl or Cmd held
};

// What a key did, so the caller knows whether to redraw or save.
enum class EditResult : uint8_t { None, Moved, Changed, ViewChanged, Save, Close, Full };

// Editing behavior on top of TextBuffer: cursor movement over soft-wrapped
// rows, scrolling, list continuation and the command shortcuts.
//   Ctrl/Cmd+S save, Ctrl/Cmd+D focus mode, Ctrl/Cmd+I word count, Esc close.
class Editor {
 public:
  explicit Editor(TextBuffer& buffer) : buf_(buffer) {}

  // Text columns and visible rows of the page.
  void setGeometry(uint16_t cols, uint16_t rows);
  // Call after loading a document: cursor to the end, scrolled into view.
  void reset();

  EditResult handle(const Key& key);

  const TextBuffer& buffer() const { return buf_; }
  uint16_t cols() const { return cols_; }
  uint16_t rows() const { return rows_; }
  size_t topRow() const { return topRow_; }
  bool dirty() const { return dirty_; }
  void markSaved() { dirty_ = false; }
  bool focusMode() const { return focusMode_; }
  bool showStats() const { return showStats_; }

 private:
  EditResult insertNewline();
  void moveVertical(long delta);
  void moveToRowEdge(bool end);
  void scrollToCursor();
  size_t lineStartOf(size_t pos) const;
  size_t lineEndOf(size_t pos) const;

  TextBuffer& buf_;
  uint16_t cols_ = 1;
  uint16_t rows_ = 1;
  size_t topRow_ = 0;
  size_t preferredCol_ = SIZE_MAX;  // column kept while moving up and down
  bool dirty_ = false;
  bool focusMode_ = false;
  bool showStats_ = false;
};

}  // namespace inkdeck
