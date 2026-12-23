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
  bool shift = false;    // on keys that move the cursor: extend the selection
};

// What a key did, so the caller knows whether to redraw or save.
// CopyTooLong: the selection does not fit the clipboard, nothing was changed.
enum class EditResult : uint8_t { None, Moved, Changed, ViewChanged, Save, Close, Full, CopyTooLong };

// Editing behavior on top of TextBuffer: cursor movement over soft-wrapped
// rows, scrolling, selection, clipboard, list continuation and the command
// shortcuts, each with Ctrl or Cmd:
//   S save, D focus mode, W word count, A select all, C copy, X cut, V paste,
//   B bold, I italic, 1 to 3 heading, 0 plain line. Esc closes.
class Editor {
 public:
  // A fixed buffer, so copying cannot run out of heap next to Bluetooth.
  static constexpr size_t kClipCapacity = 8 * 1024;

  explicit Editor(TextBuffer& buffer) : buf_(buffer) {}

  // Text columns and visible rows of the page.
  void setGeometry(uint16_t cols, uint16_t rows);
  // Call after loading a document: cursor to the end, scrolled into view. The
  // clipboard is kept, so text can be copied from one note to another.
  void reset();

  EditResult handle(const Key& key);

  const TextBuffer& buffer() const { return buf_; }
  uint16_t cols() const { return cols_; }
  uint16_t rows() const { return rows_; }
  size_t topRow() const { return topRow_; }
  bool hasSelection() const { return anchor_ != kNoAnchor && anchor_ != buf_.cursor(); }
  size_t selectionStart() const { return hasSelection() && anchor_ < buf_.cursor() ? anchor_ : buf_.cursor(); }
  size_t selectionEnd() const { return hasSelection() && anchor_ > buf_.cursor() ? anchor_ : buf_.cursor(); }
  bool dirty() const { return dirty_; }
  void markSaved() { dirty_ = false; }
  bool focusMode() const { return focusMode_; }
  bool showStats() const { return showStats_; }

 private:
  static constexpr size_t kNoAnchor = SIZE_MAX;

  EditResult handleCommand(char ch);
  EditResult copySelection(bool cut);
  // Puts the text in place of the selection, or at the cursor without one.
  EditResult replaceSelection(const char* text, size_t n);
  void eraseSelection();
  EditResult toggleEmphasis(size_t stars);
  EditResult setHeading(size_t level);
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
  size_t anchor_ = kNoAnchor;       // where the selection started; the cursor is its other end
  char lastCommand_ = 0;            // the letter of the last key, if that was a command
  size_t preferredCol_ = SIZE_MAX;  // column kept while moving up and down
  bool dirty_ = false;
  bool focusMode_ = false;
  bool showStats_ = false;
  size_t clipLen_ = 0;
  char clip_[kClipCapacity] = {};
};

}  // namespace inkdeck
