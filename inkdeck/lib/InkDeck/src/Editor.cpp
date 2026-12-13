#include "Editor.h"

#include "Markdown.h"
#include "TextLayout.h"

namespace inkdeck {

void Editor::setGeometry(const uint16_t cols, const uint16_t rows) {
  cols_ = cols > 0 ? cols : 1;
  rows_ = rows > 0 ? rows : 1;
  scrollToCursor();
}

void Editor::reset() {
  buf_.setCursor(buf_.size());
  preferredCol_ = SIZE_MAX;
  dirty_ = false;
  // Show as much of the end of the note as fits, cursor on the last row.
  const size_t row = locate(buf_.data(), buf_.size(), cols_, buf_.cursor()).row;
  topRow_ = row >= rows_ ? row - rows_ + 1 : 0;
}

size_t Editor::lineStartOf(size_t pos) const {
  const char* text = buf_.data();
  while (pos > 0 && text[pos - 1] != '\n') --pos;
  return pos;
}

size_t Editor::lineEndOf(size_t pos) const {
  const char* text = buf_.data();
  while (pos < buf_.size() && text[pos] != '\n') ++pos;
  return pos;
}

void Editor::scrollToCursor() {
  const CursorPos pos = locate(buf_.data(), buf_.size(), cols_, buf_.cursor());
  // Jump half a page instead of one row: every scroll redraws the whole
  // panel, so fewer, larger jumps mean fewer of them.
  if (pos.row < topRow_) {
    topRow_ = pos.row > rows_ / 2 ? pos.row - rows_ / 2 : 0;
  } else if (pos.row >= topRow_ + rows_) {
    topRow_ = pos.row - rows_ / 2;
  }
}

void Editor::moveVertical(const long delta) {
  const char* text = buf_.data();
  const size_t len = buf_.size();
  const CursorPos pos = locate(text, len, cols_, buf_.cursor());
  if (preferredCol_ == SIZE_MAX) preferredCol_ = pos.col;
  long target = static_cast<long>(pos.row) + delta;
  if (target < 0) {
    buf_.setCursor(0);
    return;
  }
  const size_t last = rowCount(text, len, cols_) - 1;
  if (static_cast<size_t>(target) > last) {
    buf_.setCursor(len);
    return;
  }
  buf_.setCursor(offsetAt(text, len, cols_, static_cast<size_t>(target), preferredCol_));
}

void Editor::moveToRowEdge(const bool end) {
  const char* text = buf_.data();
  const size_t len = buf_.size();
  const Row row = rowAt(text, len, cols_, locate(text, len, cols_, buf_.cursor()).row);
  buf_.setCursor(end ? lastOffsetOnRow(text, len, row) : row.start);
}

EditResult Editor::insertNewline() {
  const char* text = buf_.data();
  const size_t len = buf_.size();
  const size_t cursor = buf_.cursor();
  const size_t lineStart = lineStartOf(cursor);
  const size_t lineEnd = lineEndOf(cursor);

  if (cursor == lineEnd) {
    const LineInfo info = classifyLine(text, len, lineStart);
    const bool listLike = info.kind == LineKind::ListItem || info.kind == LineKind::Quote;
    if (listLike && info.markerEnd == lineEnd) {
      // Enter on an empty bullet ends the list: drop the bullet, keep the line.
      while (buf_.cursor() > lineStart) buf_.backspace();
      return EditResult::Changed;
    }
    char marker[16];
    const size_t n = continuationMarker(text, len, lineStart, marker, sizeof(marker));
    if (!buf_.insert('\n')) return EditResult::Full;
    if (n > 0 && !buf_.insert(marker, n)) return EditResult::Full;
    return EditResult::Changed;
  }
  return buf_.insert('\n') ? EditResult::Changed : EditResult::Full;
}

EditResult Editor::handle(const Key& key) {
  using Code = Key::Code;
  if (key.command && key.code == Code::Char) {
    switch (key.ch | 0x20) {  // either case
      case 's':
        return EditResult::Save;
      case 'd':
        focusMode_ = !focusMode_;
        return EditResult::ViewChanged;
      case 'i':
        showStats_ = !showStats_;
        return EditResult::ViewChanged;
      default:
        return EditResult::None;
    }
  }

  const bool vertical =
      key.code == Code::Up || key.code == Code::Down || key.code == Code::PageUp || key.code == Code::PageDown;
  if (!vertical) preferredCol_ = SIZE_MAX;

  const size_t sizeBefore = buf_.size();
  EditResult result = EditResult::Moved;
  switch (key.code) {
    case Code::Char:
      if (static_cast<unsigned char>(key.ch) < 0x20 || key.ch == 0x7F) return EditResult::None;
      result = buf_.insert(key.ch) ? EditResult::Changed : EditResult::Full;
      break;
    case Code::Tab:
      result = buf_.insert("  ", 2) ? EditResult::Changed : EditResult::Full;
      break;
    case Code::Enter:
      result = insertNewline();
      break;
    case Code::Backspace:
      if (buf_.cursor() == 0) return EditResult::None;
      buf_.backspace();
      result = EditResult::Changed;
      break;
    case Code::Delete:
      if (buf_.cursor() >= buf_.size()) return EditResult::None;
      buf_.deleteForward();
      result = EditResult::Changed;
      break;
    case Code::Escape:
      return EditResult::Close;
    case Code::Left:
      buf_.moveLeft();
      break;
    case Code::Right:
      buf_.moveRight();
      break;
    case Code::Up:
      moveVertical(-1);
      break;
    case Code::Down:
      moveVertical(1);
      break;
    case Code::PageUp:
      moveVertical(-static_cast<long>(rows_));
      break;
    case Code::PageDown:
      moveVertical(static_cast<long>(rows_));
      break;
    case Code::Home:
      moveToRowEdge(false);
      break;
    case Code::End:
      moveToRowEdge(true);
      break;
  }
  // Size, not the result: a "full" Enter may still have added its newline.
  if (buf_.size() != sizeBefore) dirty_ = true;
  scrollToCursor();
  return result;
}

}  // namespace inkdeck
