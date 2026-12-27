#include "JwpubHtmlSplit.h"

#include <cstdint>

namespace jwpub {
namespace {

// Wrappers a part may be cut inside; the simplifier writes them without attributes.
constexpr std::string_view WRAPPERS[] = {"div", "header"};
// Tags a part may start with.
constexpr std::string_view BLOCKS[] = {"<p>", "<h1>", "<h2>", "<h3>", "<h4>", "<ul>", "<ol>", "<div>"};
constexpr int MAX_DEPTH = 16;

struct Cut {
  size_t at = 0;
  uint8_t depth = 0;
  uint8_t open[MAX_DEPTH] = {};  // indexes into WRAPPERS, outermost first
  bool heading = false;
};

// Walks the places a new part may start.
class Scanner {
 public:
  explicit Scanner(const std::string_view html) : html_(html) {}

  bool next(Cut& cut) {
    while (pos_ < html_.size()) {
      const size_t start = html_.find('<', pos_);
      if (start == std::string_view::npos) break;
      const size_t end = html_.find('>', start);
      if (end == std::string_view::npos) break;
      pos_ = end + 1;
      const std::string_view tag = html_.substr(start, end - start + 1);
      const bool closing = tag.size() > 2 && tag[1] == '/';
      if (tag.size() > 2 && tag[tag.size() - 2] == '/') continue;  // <br/>
      const std::string_view name = tag.substr(closing ? 2 : 1, tag.size() - (closing ? 3 : 2));
      bool candidate = false;
      if (!closing && other_ == 0) {
        for (const auto block : BLOCKS) candidate |= tag == block;
      }
      if (candidate) {
        cut.at = start;
        cut.depth = depth_;
        for (int i = 0; i < depth_; ++i) cut.open[i] = open_[i];
        cut.heading = name.size() == 2 && name[0] == 'h';
      }
      track(name, closing);
      if (candidate) return true;
    }
    pos_ = html_.size();
    return false;
  }

 private:
  void track(const std::string_view name, const bool closing) {
    for (uint8_t i = 0; i < sizeof(WRAPPERS) / sizeof(WRAPPERS[0]); ++i) {
      if (name != WRAPPERS[i]) continue;
      if (closing) {
        if (depth_ > 0) --depth_;
      } else if (depth_ < MAX_DEPTH) {
        open_[depth_++] = i;
      } else {
        ++other_;  // too deep to reopen: no cuts inside
      }
      return;
    }
    if (closing) {
      if (other_ > 0) --other_;
    } else {
      ++other_;
    }
  }

  std::string_view html_;
  size_t pos_ = 0;
  int other_ = 0;  // open elements that must not be cut
  uint8_t depth_ = 0;
  uint8_t open_[MAX_DEPTH] = {};
};

// Where the part that starts at `from` ends: the last cut that fits, or the last subheading in
// the second half of the room. A block that does not fit ends at the first cut after it.
bool findEnd(const std::string_view html, const Cut& from, const size_t maxBytes, Cut& end) {
  if (html.size() - from.at <= maxBytes) return false;
  Scanner scanner(html);
  Cut cut;
  Cut fit;
  Cut heading;
  bool haveFit = false;
  bool haveHeading = false;
  while (scanner.next(cut)) {
    if (cut.at <= from.at) continue;
    if (cut.at - from.at > maxBytes) {
      if (!haveFit) {
        end = cut;
        return true;
      }
      break;
    }
    fit = cut;
    haveFit = true;
    if (cut.heading && cut.at - from.at >= maxBytes / 2) {
      heading = cut;
      haveHeading = true;
    }
  }
  if (!haveFit) return false;
  end = haveHeading ? heading : fit;
  return true;
}

}  // namespace

int htmlPart(const std::string_view html, const size_t maxBytes, const int index, std::string& out) {
  out.clear();
  Cut from;
  int part = 0;
  while (true) {
    Cut end;
    const bool more = findEnd(html, from, maxBytes, end);
    if (part == index) {
      const size_t length = (more ? end.at : html.size()) - from.at;
      // Room for the reopened and closed wrappers.
      out.reserve(length + 2 * MAX_DEPTH * 9);
      for (int i = 0; i < from.depth; ++i) out.append("<").append(WRAPPERS[from.open[i]]).append(">");
      out.append(html.substr(from.at, length));
      if (more) {
        for (int i = end.depth - 1; i >= 0; --i) out.append("</").append(WRAPPERS[end.open[i]]).append(">");
      }
    }
    ++part;
    if (!more) return part;
    from = end;
  }
}

}  // namespace jwpub
