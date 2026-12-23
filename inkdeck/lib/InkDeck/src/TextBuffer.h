#pragma once

#include <cstddef>

namespace inkdeck {

// The document being edited: one fixed array (no heap), UTF-8, with a cursor
// that always sits on a codepoint boundary. Inserts shift the tail with
// memmove, which is cheap at this size compared with one e-paper refresh.
class TextBuffer {
 public:
  // 64 KiB holds about 10,000 words. Larger files are refused on open rather
  // than truncated, so a save can never cut a note short.
  static constexpr size_t kCapacity = 64 * 1024 - 1;

  void clear();
  // Replaces the content and puts the cursor at the end. False if too large.
  bool assign(const char* text, size_t len);

  // Fills the buffer from a file: `read(dest, n)` must copy n bytes and return
  // how many it copied. Carriage returns are dropped (CRLF files become LF) and
  // NUL bytes become spaces. False, with the buffer emptied, if `len` does not
  // fit or the read came up short.
  template <typename Read>
  bool load(const size_t len, Read&& read) {
    clear();
    if (len > kCapacity || read(buf_, len) != len) return false;
    len_ = len;
    normalize();
    return true;
  }

  const char* data() const { return buf_; }  // always NUL-terminated
  size_t size() const { return len_; }
  size_t cursor() const { return cur_; }
  // Clamps to the text and backs up to a codepoint boundary.
  void setCursor(size_t pos);

  bool insert(char c) { return insert(&c, 1); }
  bool insert(const char* text, size_t n);
  void backspace();                    // deletes the codepoint before the cursor
  void deleteForward();                // deletes the codepoint after the cursor
  void erase(size_t from, size_t to);  // deletes [from, to), cursor to `from`
  void moveLeft();
  void moveRight();

  // Words are space-separated runs that hold a letter or digit.
  size_t wordCount() const;

 private:
  size_t prevBoundary(size_t pos) const;
  size_t nextBoundary(size_t pos) const;
  void normalize();

  char buf_[kCapacity + 1] = {};
  size_t len_ = 0;
  size_t cur_ = 0;
};

// True for a UTF-8 continuation byte (10xxxxxx).
inline bool isContinuation(const char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; }

}  // namespace inkdeck
