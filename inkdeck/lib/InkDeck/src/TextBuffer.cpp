#include "TextBuffer.h"

#include <cstring>

namespace inkdeck {

void TextBuffer::clear() {
  len_ = 0;
  cur_ = 0;
  buf_[0] = '\0';
}

bool TextBuffer::assign(const char* text, const size_t len) {
  if (len > kCapacity) return false;
  if (len > 0) memcpy(buf_, text, len);
  len_ = len;
  buf_[len_] = '\0';
  cur_ = len_;
  return true;
}

void TextBuffer::normalize() {
  size_t out = 0;
  for (size_t i = 0; i < len_; ++i) {
    const char c = buf_[i];
    if (c == '\r') continue;
    buf_[out++] = c == '\0' ? ' ' : c;
  }
  len_ = out;
  buf_[len_] = '\0';
  cur_ = len_;
}

void TextBuffer::setCursor(size_t pos) {
  if (pos > len_) pos = len_;
  while (pos > 0 && pos < len_ && isContinuation(buf_[pos])) --pos;
  cur_ = pos;
}

bool TextBuffer::insert(const char* text, const size_t n) {
  if (n == 0) return true;
  if (n > kCapacity - len_) return false;
  memmove(buf_ + cur_ + n, buf_ + cur_, len_ - cur_ + 1);  // +1 keeps the NUL
  memcpy(buf_ + cur_, text, n);
  len_ += n;
  cur_ += n;
  return true;
}

size_t TextBuffer::prevBoundary(size_t pos) const {
  if (pos == 0) return 0;
  --pos;
  while (pos > 0 && isContinuation(buf_[pos])) --pos;
  return pos;
}

size_t TextBuffer::nextBoundary(size_t pos) const {
  if (pos >= len_) return len_;
  ++pos;
  while (pos < len_ && isContinuation(buf_[pos])) ++pos;
  return pos;
}

void TextBuffer::erase(const size_t from, const size_t to) {
  memmove(buf_ + from, buf_ + to, len_ - to + 1);
  len_ -= to - from;
}

void TextBuffer::backspace() {
  if (cur_ == 0) return;
  const size_t from = prevBoundary(cur_);
  erase(from, cur_);
  cur_ = from;
}

void TextBuffer::deleteForward() {
  if (cur_ >= len_) return;
  erase(cur_, nextBoundary(cur_));
}

void TextBuffer::moveLeft() { cur_ = prevBoundary(cur_); }

void TextBuffer::moveRight() { cur_ = nextBoundary(cur_); }

size_t TextBuffer::wordCount() const {
  // A word is a run of non-space characters holding at least one letter or
  // digit, so list bullets, "#" and "---" are not counted.
  size_t words = 0;
  bool counted = false;
  for (size_t i = 0; i < len_; ++i) {
    const unsigned char c = static_cast<unsigned char>(buf_[i]);
    if (c == ' ' || c == '\n' || c == '\t' || c == '\r') {
      counted = false;
    } else if (!counted && (c >= 0x80 || (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z'))) {
      ++words;
      counted = true;
    }
  }
  return words;
}

}  // namespace inkdeck
