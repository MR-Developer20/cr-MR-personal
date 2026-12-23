#include "NameField.h"

#include <cstring>

namespace inkdeck {

namespace {

bool allowedInName(const char c) {
  const unsigned char u = static_cast<unsigned char>(c);
  return u >= 0x20 && u != 0x7F && strchr("\\/:*?\"<>|", c) == nullptr;
}

}  // namespace

void NameField::set(const std::string& text) {
  len_ = text.size() < kMaxLength ? text.size() : kMaxLength;
  while (len_ > 0 && len_ < text.size() && isContinuation(text[len_])) --len_;
  memcpy(buf_, text.data(), len_);
  buf_[len_] = '\0';
  cur_ = len_;
}

NameField::Result NameField::handle(const Key& key) {
  using Code = Key::Code;
  const size_t cursorBefore = cur_;
  const size_t lengthBefore = len_;
  switch (key.code) {
    case Code::Enter:
      return Result::Submit;
    case Code::Escape:
      return Result::Cancel;
    case Code::Char:
      if (key.command || !allowedInName(key.ch) || len_ >= kMaxLength) return Result::None;
      memmove(buf_ + cur_ + 1, buf_ + cur_, len_ - cur_ + 1);  // +1 keeps the NUL
      buf_[cur_++] = key.ch;
      ++len_;
      break;
    case Code::Backspace: {
      size_t from = cur_;
      while (from > 0 && isContinuation(buf_[--from])) {
      }
      memmove(buf_ + from, buf_ + cur_, len_ - cur_ + 1);
      len_ -= cur_ - from;
      cur_ = from;
      break;
    }
    case Code::Delete: {
      size_t to = cur_ < len_ ? cur_ + 1 : cur_;
      while (to < len_ && isContinuation(buf_[to])) ++to;
      memmove(buf_ + cur_, buf_ + to, len_ - to + 1);
      len_ -= to - cur_;
      break;
    }
    case Code::Left:
      while (cur_ > 0 && isContinuation(buf_[--cur_])) {
      }
      break;
    case Code::Right:
      if (cur_ < len_) ++cur_;
      while (cur_ < len_ && isContinuation(buf_[cur_])) ++cur_;
      break;
    case Code::Home:
      cur_ = 0;
      break;
    case Code::End:
      cur_ = len_;
      break;
    default:
      return Result::None;
  }
  return cur_ != cursorBefore || len_ != lengthBefore ? Result::Changed : Result::None;
}

std::string NameField::cleaned() const {
  size_t from = 0;
  size_t to = len_;
  while (from < to && (buf_[from] == ' ' || buf_[from] == '.')) ++from;
  while (to > from && (buf_[to - 1] == ' ' || buf_[to - 1] == '.')) --to;
  return std::string(buf_ + from, to - from);
}

}  // namespace inkdeck
