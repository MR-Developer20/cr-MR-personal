#pragma once

#include <cstddef>
#include <string>

#include "Editor.h"

namespace inkdeck {

// One line of text for a note or folder name. Takes only characters that a FAT
// card allows in a file name.
class NameField {
 public:
  // In bytes. Leaves room for ".md.bak" in the 128-byte names Notes.cpp reads.
  static constexpr size_t kMaxLength = 100;

  enum class Result { None, Changed, Submit, Cancel };

  // Starts with `text` (cut to kMaxLength) and the cursor at its end.
  void set(const std::string& text);
  Result handle(const Key& key);

  const char* text() const { return buf_; }
  size_t size() const { return len_; }
  size_t cursor() const { return cur_; }

  // The name to use: without spaces or dots at either end, which FAT drops or
  // which would hide the file. Empty when nothing usable was typed.
  std::string cleaned() const;

 private:
  char buf_[kMaxLength + 1] = {};
  size_t len_ = 0;
  size_t cur_ = 0;
};

}  // namespace inkdeck
