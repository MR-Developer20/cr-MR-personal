#include "JwpubHtmlSimplifier.h"

#include <cstring>

namespace {

// Tags passed through (without attributes).
constexpr const char* kKeep[] = {"h1", "h2", "h3", "h4", "h5", "h6",  "p",   "strong", "b",
                                 "em", "i",  "ul", "ol", "li", "div", "sup", "sub",    "header"};
// Elements dropped together with everything inside them.
constexpr const char* kDrop[] = {"figure", "textarea", "label", "script", "style"};

bool inList(const char* name, const char* const* list, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (strcmp(name, list[i]) == 0) return true;
  }
  return false;
}

// Scripture mode: elements dropped by class. Footnote and cross-reference letters lead
// nowhere on the device, and without them the footnotes have nothing to refer to.
constexpr const char* kDropClasses[] = {"fn", "m", "groupFootnote"};

constexpr char kClassAttr[] = " class=";
constexpr uint8_t kClassAttrLen = sizeof(kClassAttr) - 1;

bool isNameChar(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

}  // namespace

void JwpubHtmlSimplifier::feed(const uint8_t* data, size_t len) {
  for (size_t i = 0; i < len && !overflow_; i++) {
    process(static_cast<char>(data[i]));
  }
}

void JwpubHtmlSimplifier::put(const char* s, size_t len) {
  if (out_.size() + len > maxBytes_) {
    overflow_ = true;
    return;
  }
  out_.append(s, len);
}

// Text and entities pass through unchanged, except that Scripture mode drops the stress and
// syllable marks in names (U+02B9 and U+00B7), which the built-in reader fonts partly lack.
void JwpubHtmlSimplifier::putText(char c) {
  if (skipDepth_ > 0 || region_ == Region::Dropped) return;
  if (!scripture_) {
    put(c);
    return;
  }
  if (heldByte_ != 0) {
    const char held = heldByte_;
    heldByte_ = 0;
    if ((held == '\xCA' && c == '\xB9') || (held == '\xC2' && c == '\xB7')) return;
    put(held);
  } else if (c == '\xCA' || c == '\xC2') {
    heldByte_ = c;
    return;
  }
  put(c);
}

void JwpubHtmlSimplifier::process(char c) {
  if (!inTag_) {
    if (c == '<') {
      inTag_ = true;
      closing_ = nameDone_ = selfClosing_ = markup_ = false;
      quote_ = 0;
      nameLen_ = 0;
      attrMatch_ = classLen_ = 0;
      inClass_ = false;
      return;
    }
    putText(c);
    return;
  }
  if (markup_) {
    if (c == '>') inTag_ = false;
    return;
  }
  if (nameLen_ == 0 && !closing_ && !nameDone_ && (c == '!' || c == '?')) {
    markup_ = true;
    return;
  }
  if (quote_ != 0) {  // inside an attribute value; a '>' here does not end the tag
    if (c == quote_) quote_ = 0;
    if (inClass_) {
      if (quote_ == 0 || c == ' ') {
        inClass_ = false;
      } else if (classLen_ + 1u < sizeof(class_)) {
        class_[classLen_++] = c;
      }
    }
    return;
  }
  if (c == '>') {
    inTag_ = false;
    endTag();
    return;
  }
  if (!nameDone_) {
    if (c == '/' && nameLen_ == 0 && !closing_) {
      closing_ = true;
      return;
    }
    if (isNameChar(c)) {
      if (nameLen_ + 1u < sizeof(name_)) {
        name_[nameLen_++] = static_cast<char>(c | 0x20);
      } else {
        nameLen_ = sizeof(name_);  // too long for any tag we know; never matches
      }
      return;
    }
    nameDone_ = true;
  }
  if (c == '"' || c == '\'') {
    quote_ = c;
    inClass_ = attrMatch_ == kClassAttrLen;
    attrMatch_ = 0;
    return;
  }
  attrMatch_ = c == kClassAttr[attrMatch_] ? attrMatch_ + 1 : (c == ' ' ? 1 : 0);
  if (c == '/') {
    selfClosing_ = true;
  } else if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
    selfClosing_ = false;  // a '/' only counts right before '>'
  }
}

void JwpubHtmlSimplifier::endTag() {
  if (nameLen_ == 0 || nameLen_ >= sizeof(name_)) return;  // comments, doctype, unknown long names
  name_[nameLen_] = '\0';
  if (scripture_ && endScriptureTag()) return;
  if (inList(name_, kDrop, sizeof(kDrop) / sizeof(kDrop[0]))) {
    if (selfClosing_) return;
    if (closing_) {
      if (skipDepth_ > 0) skipDepth_--;
    } else if (skipDepth_ < UINT8_MAX) {
      skipDepth_++;
    }
    return;
  }
  if (skipDepth_ > 0) return;
  if (strcmp(name_, "br") == 0) {
    put("<br/>", 5);
    return;
  }
  if (!inList(name_, kKeep, sizeof(kKeep) / sizeof(kKeep[0]))) return;
  put('<');
  if (closing_) put('/');
  put(name_, nameLen_);
  if (selfClosing_ && !closing_) put('/');
  put('>');
}

bool JwpubHtmlSimplifier::endScriptureTag() {
  class_[classLen_] = '\0';
  if (region_ == Region::None) {
    const bool span = strcmp(name_, "span") == 0;
    if (closing_ || selfClosing_ || classLen_ == 0 || (!span && strcmp(name_, "div") != 0)) return false;
    if (inList(class_, kDropClasses, sizeof(kDropClasses) / sizeof(kDropClasses[0]))) {
      region_ = Region::Dropped;
    } else if (span && strcmp(class_, "vl") == 0) {
      region_ = Region::VerseNumber;
      put("<sup>", 5);
    } else {
      return false;
    }
    memcpy(regionTag_, name_, nameLen_ + 1u);
    regionDepth_ = 1;
    return true;
  }
  if (strcmp(name_, regionTag_) == 0 && !selfClosing_) {
    if (!closing_) {
      if (regionDepth_ < UINT8_MAX) regionDepth_++;
    } else if (--regionDepth_ == 0) {
      if (region_ == Region::VerseNumber) put("</sup>", 6);
      region_ = Region::None;
    }
    return true;
  }
  return region_ == Region::Dropped;
}
