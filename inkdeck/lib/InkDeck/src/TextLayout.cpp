#include "TextLayout.h"

namespace inkdeck {

size_t countCodepoints(const char* text, const size_t from, const size_t to) {
  size_t n = 0;
  for (size_t i = from; i < to; ++i) {
    if (!isContinuation(text[i])) ++n;
  }
  return n;
}

size_t offsetForColumn(const char* text, const size_t from, const size_t to, const size_t col) {
  size_t i = from;
  for (size_t c = 0; c < col && i < to; ++c) {
    ++i;
    while (i < to && isContinuation(text[i])) ++i;
  }
  return i;
}

CursorPos locate(const char* text, const size_t len, const uint16_t cols, const size_t cursor) {
  CursorPos pos;
  forEachRow(text, len, cols, [&](const size_t index, const Row& row) {
    // The cursor belongs to the first row whose span (up to the next row) holds
    // it; a cursor on a soft-wrap space stays at the end of the upper row.
    const bool last = row.next >= len && !(row.end < len && text[row.end] == '\n');
    if (cursor < row.next || last) {
      pos.row = index;
      pos.col = countCodepoints(text, row.start, cursor < row.end ? cursor : row.end);
      return false;
    }
    return true;
  });
  return pos;
}

Row rowAt(const char* text, const size_t len, const uint16_t cols, const size_t wanted) {
  Row found;
  forEachRow(text, len, cols, [&](const size_t index, const Row& row) {
    found = row;
    return index < wanted;
  });
  return found;
}

size_t rowCount(const char* text, const size_t len, const uint16_t cols) {
  size_t count = 0;
  forEachRow(text, len, cols, [&](size_t, const Row&) {
    ++count;
    return true;
  });
  return count;
}

size_t lastOffsetOnRow(const char* text, const size_t len, const Row& row) {
  if (row.end != row.next || row.next >= len || row.end == row.start) return row.end;
  size_t pos = row.end - 1;
  while (pos > row.start && isContinuation(text[pos])) --pos;
  return pos;
}

size_t offsetAt(const char* text, const size_t len, const uint16_t cols, const size_t row, const size_t col) {
  const Row r = rowAt(text, len, cols, row);
  const size_t at = offsetForColumn(text, r.start, r.end, col);
  const size_t last = lastOffsetOnRow(text, len, r);
  return at > last ? last : at;
}

}  // namespace inkdeck
