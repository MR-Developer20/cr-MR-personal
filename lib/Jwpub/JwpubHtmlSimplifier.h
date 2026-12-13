#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Streaming JWPUB HTML -> minimal XHTML for the styled text viewer.
//
// Keeps structure the viewer can style (headings, paragraphs, lists, divs, bold,
// italic, superscripts) with all attributes removed, keeps text and entities as they are,
// drops other tags but keeps their text, and drops whole elements that have no
// meaning on the device (images, figures, answer boxes). Real entries shrink
// from ~20 KB of class-heavy markup to a few KB.
class JwpubHtmlSimplifier {
 public:
  // Appends to `out`; fails (see ok()) once `out` would exceed `maxBytes`.
  JwpubHtmlSimplifier(std::string& out, size_t maxBytes) : out_(out), maxBytes_(maxBytes) {}

  void feed(const uint8_t* data, size_t len);
  // False when the output hit the size cap.
  bool ok() const { return !overflow_; }

 private:
  void process(char c);
  void endTag();
  void put(const char* s, size_t len);
  void put(char c) { put(&c, 1); }

  std::string& out_;
  const size_t maxBytes_;
  bool overflow_ = false;

  bool inTag_ = false;
  bool closing_ = false;
  bool nameDone_ = false;
  bool selfClosing_ = false;
  bool markup_ = false;  // <!...> or <?...>: skipped to the next '>', quotes ignored
  char quote_ = 0;       // quote char while inside an attribute value
  char name_[12] = {};
  uint8_t nameLen_ = 0;
  uint8_t skipDepth_ = 0;  // > 0 while inside a dropped element
};
