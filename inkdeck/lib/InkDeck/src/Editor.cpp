#include "Editor.h"

#include <cstring>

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
  anchor_ = kNoAnchor;
  lastCommand_ = 0;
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

void Editor::eraseSelection() {
  if (hasSelection()) buf_.erase(selectionStart(), selectionEnd());
  anchor_ = kNoAnchor;
}

EditResult Editor::replaceSelection(const char* text, const size_t n) {
  // Check first: a paste that does not fit must not delete the selection.
  if (buf_.size() - (selectionEnd() - selectionStart()) + n > TextBuffer::kCapacity) return EditResult::Full;
  eraseSelection();
  buf_.insert(text, n);
  return EditResult::Changed;
}

EditResult Editor::copySelection(const bool cut) {
  if (!hasSelection()) return EditResult::None;
  const size_t n = selectionEnd() - selectionStart();
  if (n > kClipCapacity) return EditResult::CopyTooLong;
  memcpy(clip_, buf_.data() + selectionStart(), n);
  clipLen_ = n;
  if (!cut) return EditResult::None;
  eraseSelection();
  return EditResult::Changed;
}

// One star is italic, two are bold, three are both: so a run of stars holds
// italic if it is odd and bold from two on, and each toggles on its own.
EditResult Editor::toggleEmphasis(const size_t stars) {
  static constexpr char kStars[] = "****";
  const char* text = buf_.data();
  const size_t len = buf_.size();
  size_t from = selectionStart();
  size_t to = selectionEnd();
  if (hasSelection()) {
    // Emphasis must touch the words: leave out spaces, and stars picked up
    // with them.
    const auto blank = [](const char c) { return c == ' ' || c == '\n' || c == '\t'; };
    while (from < to && blank(text[from])) ++from;
    while (to > from && blank(text[to - 1])) --to;
    while (to - from > 2 && text[from] == '*' && text[to - 1] == '*') {
      ++from;
      --to;
    }
    if (from == to) return EditResult::None;
  }
  size_t before = 0;
  while (before < from && text[from - 1 - before] == '*') ++before;
  size_t after = 0;
  while (to + after < len && text[to + after] == '*') ++after;

  const auto holds = [&](const size_t run) { return stars == 1 ? run % 2 == 1 : run >= 2; };
  if (from == to && before == 0 && holds(after) && from > 0 && text[from - 1] != ' ' && text[from - 1] != '\n') {
    // At the end of emphasized text: step out of it.
    buf_.setCursor(from + stars);
    return EditResult::Moved;
  }
  const bool remove = holds(before) && holds(after);
  if (!remove && len + 2 * stars > TextBuffer::kCapacity) return EditResult::Full;
  // The far end first, so `from` stays right.
  if (remove) {
    buf_.erase(to, to + stars);
    buf_.erase(from - stars, from);
    from -= stars;
    to -= stars;
  } else {
    buf_.setCursor(to);
    buf_.insert(kStars, stars);
    buf_.setCursor(from);
    buf_.insert(kStars, stars);
    from += stars;
    to += stars;
  }
  anchor_ = from == to ? kNoAnchor : from;
  buf_.setCursor(to);
  return EditResult::Changed;
}

// Makes the cursor's line a heading of this level; the same level again, or
// level 0, makes it plain.
EditResult Editor::setHeading(const size_t level) {
  static constexpr char kMarkers[] = "### ";
  const char* text = buf_.data();
  const size_t lineStart = lineStartOf(buf_.cursor());
  const LineInfo info = classifyLine(text, buf_.size(), lineStart);
  size_t oldLevel = 0;
  size_t oldMarker = 0;
  if (info.kind == LineKind::Heading) {
    oldMarker = info.markerEnd - lineStart;
    while (oldLevel < oldMarker && text[lineStart + oldLevel] == '#') ++oldLevel;
  }
  const size_t newLevel = level == oldLevel ? 0 : level;
  const size_t newMarker = newLevel == 0 ? 0 : newLevel + 1;
  if (oldMarker == 0 && newMarker == 0) return EditResult::None;
  if (buf_.size() - oldMarker + newMarker > TextBuffer::kCapacity) return EditResult::Full;

  const size_t column = buf_.cursor() - lineStart;
  buf_.erase(lineStart, lineStart + oldMarker);
  if (newMarker > 0) buf_.insert(kMarkers + 3 - newLevel, newMarker);
  buf_.setCursor(lineStart + newMarker + (column > oldMarker ? column - oldMarker : 0));
  anchor_ = kNoAnchor;
  return EditResult::Changed;
}

EditResult Editor::handleCommand(const char ch) {
  switch (ch | 0x20) {  // either case; digits stay the same
    case 's':
      return EditResult::Save;
    case 'd':
      focusMode_ = !focusMode_;
      return EditResult::ViewChanged;
    case 'w':
      showStats_ = !showStats_;
      return EditResult::ViewChanged;
    case 'a':
      anchor_ = 0;
      buf_.setCursor(buf_.size());
      return EditResult::Moved;
    case 'c':
      return copySelection(false);
    case 'x':
      return copySelection(true);
    case 'v':
      return clipLen_ > 0 ? replaceSelection(clip_, clipLen_) : EditResult::None;
    case 'b':
      return toggleEmphasis(2);
    case 'i':
      return toggleEmphasis(1);
    case '0':
    case '1':
    case '2':
    case '3':
      return setHeading(static_cast<size_t>(ch - '0'));
    default:
      return EditResult::None;
  }
}

EditResult Editor::handle(const Key& key) {
  using Code = Key::Code;
  // Letting go of Ctrl before the letter can report that letter once more, now
  // as text. After Ctrl+A it would replace the whole note.
  const char previous = lastCommand_;
  lastCommand_ = key.code == Code::Char && key.command ? static_cast<char>(key.ch | 0x20) : 0;
  if (previous != 0 && hasSelection() && key.code == Code::Char && !key.command && (key.ch | 0x20) == previous) {
    return EditResult::None;
  }

  const bool vertical =
      key.code == Code::Up || key.code == Code::Down || key.code == Code::PageUp || key.code == Code::PageDown;
  const bool moves =
      vertical || key.code == Code::Left || key.code == Code::Right || key.code == Code::Home || key.code == Code::End;
  if (!vertical) preferredCol_ = SIZE_MAX;

  // Left and Right drop a selection by going to that end of it.
  const bool leavesSelection = hasSelection() && !key.shift && (key.code == Code::Left || key.code == Code::Right);
  const size_t leaveTo = key.code == Code::Left ? selectionStart() : selectionEnd();
  if (moves && !key.shift) anchor_ = kNoAnchor;
  if (moves && key.shift && anchor_ == kNoAnchor) anchor_ = buf_.cursor();

  const size_t sizeBefore = buf_.size();
  EditResult result = EditResult::Moved;
  switch (key.code) {
    case Code::Char:
      if (key.command) {
        result = handleCommand(key.ch);
        break;
      }
      if (static_cast<unsigned char>(key.ch) < 0x20 || key.ch == 0x7F) return EditResult::None;
      result = replaceSelection(&key.ch, 1);
      break;
    case Code::Tab:
      result = replaceSelection("  ", 2);
      break;
    case Code::Enter:
      // In a full note the size can end up the same, so note the change here.
      if (hasSelection()) dirty_ = true;
      eraseSelection();
      result = insertNewline();
      break;
    case Code::Backspace:
    case Code::Delete:
      if (hasSelection()) {
        eraseSelection();
      } else if (key.code == Code::Backspace) {
        if (buf_.cursor() == 0) return EditResult::None;
        buf_.backspace();
      } else {
        if (buf_.cursor() >= buf_.size()) return EditResult::None;
        buf_.deleteForward();
      }
      result = EditResult::Changed;
      break;
    case Code::Escape:
      return EditResult::Close;
    case Code::Left:
    case Code::Right:
      if (leavesSelection) {
        buf_.setCursor(leaveTo);
      } else if (key.code == Code::Left) {
        buf_.moveLeft();
      } else {
        buf_.moveRight();
      }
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
  // An anchor the cursor is on selects nothing; drop it, or typing would turn
  // it into a selection.
  if (!hasSelection()) anchor_ = kNoAnchor;
  // Size too: a "full" Enter may still have added its newline.
  if (result == EditResult::Changed || buf_.size() != sizeBefore) dirty_ = true;
  if (result != EditResult::None && result != EditResult::ViewChanged) scrollToCursor();
  return result;
}

}  // namespace inkdeck
