#pragma once

#include <cstddef>
#include <cstdint>

#include "TextBuffer.h"

namespace inkdeck {

// Soft-wrap layout for a monospaced column: every codepoint is one cell, so a
// row is just a byte range. Nothing is cached; each query re-wraps from the
// top: one pass over at most 64 KiB per query.
struct Row {
  size_t start = 0;      // first byte drawn
  size_t end = 0;        // one past the last byte drawn
  size_t next = 0;       // first byte of the following row
  size_t lineStart = 0;  // start of the hard line (paragraph) this row belongs to
};

// Codepoints in text[from, to).
size_t countCodepoints(const char* text, size_t from, size_t to);
// Byte offset of column `col` within text[from, to), clamped to `to`.
size_t offsetForColumn(const char* text, size_t from, size_t to, size_t col);

// Calls fn(index, row) for each row in order; fn returns false to stop early.
// A row breaks at '\n', otherwise after the last space that fits, otherwise
// mid-word at `cols`. A text ending in '\n' (or an empty text) ends with an
// empty row so the cursor has somewhere to be.
template <typename Fn>
void forEachRow(const char* text, const size_t len, const uint16_t cols, Fn&& fn) {
  const size_t width = cols > 0 ? cols : 1;
  size_t pos = 0;
  size_t lineStart = 0;
  size_t index = 0;
  for (;;) {
    Row row;
    row.start = pos;
    row.lineStart = lineStart;
    size_t cells = 0;
    size_t lastSpace = SIZE_MAX;
    size_t i = pos;
    bool hardBreak = false;
    while (i < len) {
      const char c = text[i];
      if (c == '\n') {
        hardBreak = true;
        break;
      }
      if (cells == width) break;
      if (c == ' ') lastSpace = i;
      ++i;
      while (i < len && isContinuation(text[i])) ++i;
      ++cells;
    }
    if (hardBreak) {
      row.end = i;
      row.next = i + 1;
      lineStart = row.next;
    } else if (i >= len) {
      row.end = len;
      row.next = len;
    } else if (text[i] == ' ') {
      row.end = i;  // the overflowing character is itself the break
      row.next = i + 1;
    } else if (lastSpace != SIZE_MAX && lastSpace > pos) {
      row.end = lastSpace;
      row.next = lastSpace + 1;
    } else {
      row.end = i;
      row.next = i;
    }
    const bool last = row.next >= len && !hardBreak;
    if (!fn(index, row) || last) return;
    // A final '\n' still gets its empty row on the next pass.
    pos = row.next;
    ++index;
  }
}

struct CursorPos {
  size_t row = 0;
  size_t col = 0;
};

// Row and column of byte offset `cursor`.
CursorPos locate(const char* text, size_t len, uint16_t cols, size_t cursor);
// Total rows (at least one).
size_t rowCount(const char* text, size_t len, uint16_t cols);
// Byte offset of (row, col), with both clamped to the text. On a row broken
// inside a word, its end belongs to the next row, so the last offset that
// stays on the row is one character earlier.
size_t offsetAt(const char* text, size_t len, uint16_t cols, size_t row, size_t col);
// The last cursor offset that still sits on `row` (see offsetAt).
size_t lastOffsetOnRow(const char* text, size_t len, const Row& row);
// The row with this index; the last row if it is past the end.
Row rowAt(const char* text, size_t len, uint16_t cols, size_t row);

}  // namespace inkdeck
