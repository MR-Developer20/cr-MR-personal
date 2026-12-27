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
//
// Scripture mode is for Bible chapters: verse numbers become superscripts, and the footnotes,
// the reference letters and the pronunciation marks inside names are dropped.
class JwpubHtmlSimplifier {
 public:
  enum class Mode : uint8_t { Article, Scripture };

  // Appends to `out`; fails (see ok()) once `out` would exceed `maxBytes`.
  JwpubHtmlSimplifier(std::string& out, size_t maxBytes, Mode mode = Mode::Article)
      : out_(out), maxBytes_(maxBytes), scripture_(mode == Mode::Scripture) {}

  void feed(const uint8_t* data, size_t len);
  // False when the output hit the size cap.
  bool ok() const { return !overflow_; }

 private:
  void process(char c);
  void endTag();
  // Scripture mode's class rules. True when the tag needs no further handling.
  bool endScriptureTag();
  void putText(char c);
  void put(const char* s, size_t len);
  void put(char c) { put(&c, 1); }

  std::string& out_;
  const size_t maxBytes_;
  const bool scripture_;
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

  // Scripture mode only.
  uint8_t attrMatch_ = 0;  // characters of " class=" seen so far
  bool inClass_ = false;
  char class_[16] = {};  // first class name of the current tag
  uint8_t classLen_ = 0;
  enum class Region : uint8_t { None, Dropped, VerseNumber };
  Region region_ = Region::None;
  char regionTag_[5] = {};   // "span" or "div"
  uint8_t regionDepth_ = 0;  // open regionTag_ elements, the region's own included
  char heldByte_ = 0;        // first byte of a possible pronunciation mark
};
