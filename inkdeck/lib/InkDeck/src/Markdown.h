#pragma once

#include <cstddef>

namespace inkdeck {

// Just enough Markdown to style the editor: the syntax stays visible (as in a
// plain-text editor) but its markers are drawn in gray and headings in bold.
enum class LineKind : unsigned char { Body, Heading, Quote, ListItem, Fence };

struct LineInfo {
  LineKind kind = LineKind::Body;
  size_t markerEnd = 0;  // byte offset just past the leading marker and its space
};

// Classifies the hard line that starts at `lineStart`.
LineInfo classifyLine(const char* text, size_t len, size_t lineStart);

// True for an emphasis or code marker ('*', '_' or '`') at text[i]. An
// underscore inside a word (snake_case) is not markup.
bool isInlineMarker(const char* text, size_t len, size_t i);

// The marker to start the next line with when Enter is pressed at the end of
// a list item or quote: "- ", "> ", or the next number for "1. ". Writes it to
// `out` (NUL-terminated) and returns its length; 0 for other lines. Leading
// indentation is kept.
size_t continuationMarker(const char* text, size_t len, size_t lineStart, char* out, size_t outLen);

}  // namespace inkdeck
