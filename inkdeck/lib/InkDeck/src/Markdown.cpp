#include "Markdown.h"

#include <cstdio>
#include <cstring>

namespace inkdeck {

namespace {

bool isDigit(const char c) { return c >= '0' && c <= '9'; }

bool isWordChar(const char c) {
  return isDigit(c) || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z') || static_cast<unsigned char>(c) >= 0x80;
}

// Past the marker's single following space, or at `end` when the line stops.
size_t afterSpace(const char* text, const size_t end, size_t i) { return i < end && text[i] == ' ' ? i + 1 : i; }

size_t lineEnd(const char* text, const size_t len, const size_t lineStart) {
  const void* nl = memchr(text + lineStart, '\n', len - lineStart);
  return nl ? static_cast<size_t>(static_cast<const char*>(nl) - text) : len;
}

}  // namespace

LineInfo classifyLine(const char* text, const size_t len, const size_t lineStart) {
  LineInfo info;
  const size_t end = lineEnd(text, len, lineStart);
  size_t i = lineStart;

  if (end - i >= 3 && strncmp(text + i, "```", 3) == 0) {
    info.kind = LineKind::Fence;
    info.markerEnd = end;
    return info;
  }

  size_t hashes = 0;
  while (i + hashes < end && text[i + hashes] == '#') ++hashes;
  if (hashes >= 1 && hashes <= 6 && (i + hashes == end || text[i + hashes] == ' ')) {
    info.kind = LineKind::Heading;
    info.markerEnd = afterSpace(text, end, i + hashes);
    return info;
  }

  if (i < end && text[i] == '>') {
    info.kind = LineKind::Quote;
    info.markerEnd = afterSpace(text, end, i + 1);
    return info;
  }

  while (i < end && text[i] == ' ') ++i;  // nested lists are indented
  if (i + 1 < end && (text[i] == '-' || text[i] == '*' || text[i] == '+') && text[i + 1] == ' ') {
    info.kind = LineKind::ListItem;
    info.markerEnd = i + 2;
    return info;
  }
  size_t digits = 0;
  while (i + digits < end && isDigit(text[i + digits])) ++digits;
  if (digits > 0 && digits <= 9 && i + digits + 1 < end && (text[i + digits] == '.' || text[i + digits] == ')') &&
      text[i + digits + 1] == ' ') {
    info.kind = LineKind::ListItem;
    info.markerEnd = i + digits + 2;
  }
  return info;
}

bool isInlineMarker(const char* text, const size_t len, const size_t i) {
  const char c = text[i];
  if (c == '*' || c == '`') return true;
  if (c != '_') return false;
  const bool wordBefore = i > 0 && isWordChar(text[i - 1]);
  const bool wordAfter = i + 1 < len && isWordChar(text[i + 1]);
  return !(wordBefore && wordAfter);
}

size_t continuationMarker(const char* text, const size_t len, const size_t lineStart, char* out, const size_t outLen) {
  if (outLen == 0) return 0;
  out[0] = '\0';
  const LineInfo info = classifyLine(text, len, lineStart);
  if (info.kind != LineKind::ListItem && info.kind != LineKind::Quote) return 0;

  size_t n = info.markerEnd - lineStart;
  if (n + 1 > outLen) return 0;
  memcpy(out, text + lineStart, n);
  out[n] = '\0';

  // "3. " continues as "4. ", keeping the indentation and the '.' or ')'.
  size_t i = 0;
  while (i < n && out[i] == ' ') ++i;
  if (info.kind == LineKind::ListItem && isDigit(out[i])) {
    unsigned long number = 0;
    size_t d = i;
    while (d < n && isDigit(out[d])) number = number * 10 + static_cast<unsigned long>(out[d++] - '0');
    const char closer = out[d];
    const int written = snprintf(out + i, outLen - i, "%lu%c ", number + 1, closer);
    if (written <= 0 || static_cast<size_t>(written) >= outLen - i) {
      out[0] = '\0';
      return 0;
    }
    n = i + static_cast<size_t>(written);
  }
  return n;
}

}  // namespace inkdeck
