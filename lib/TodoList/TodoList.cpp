#include "TodoList.h"

#include <Utf8.h>

#include <algorithm>

namespace todo {

namespace {
// What a line keeps: the id, two tabs, the state, the longest text and room for one
// multi-byte character that the text cut may split.
constexpr size_t LINE_KEEP_BYTES = MAX_ID_BYTES + 3 + MAX_TEXT_BYTES + 3;
constexpr std::string_view HEADER_PREFIX = "CPTODO ";
// The longest line of an edits message: kind, id, state, text, three tabs and the line break.
constexpr size_t EDIT_LINE_BYTES = 1 + MAX_ID_BYTES + 1 + MAX_TEXT_BYTES + 4;

const Item* findItem(const std::vector<Item>& items, const std::string_view id) {
  const auto it = std::find_if(items.begin(), items.end(), [&id](const Item& item) { return item.id == id; });
  return it == items.end() ? nullptr : &*it;
}

void dropTrailingCr(std::string& s) {
  if (!s.empty() && s.back() == '\r') s.pop_back();
}
}  // namespace

bool isValidId(const std::string_view id) {
  if (id.empty() || id.size() > MAX_ID_BYTES) return false;
  return std::all_of(id.begin(), id.end(), [](const char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
  });
}

bool hasLocalEdits(const std::vector<Item>& items) { return std::any_of(items.begin(), items.end(), hasLocalEdit); }

std::string newItemId(const std::vector<Item>& items, const uint64_t random) {
  if (random == 0) return {};
  static constexpr char DIGITS[] = "0123456789abcdef";
  std::string id(MAX_ID_BYTES, '0');
  for (size_t i = 0; i < id.size(); ++i) id[i] = DIGITS[(random >> (60 - 4 * i)) & 0xF];
  if (findItem(items, id)) return {};
  return id;
}

void setLocalText(Item& item, const std::string_view text) {
  const int length = utf8SafeTruncateBuffer(text.data(), static_cast<int>(std::min(text.size(), MAX_TEXT_BYTES)));
  item.text.assign(text.data(), static_cast<size_t>(length));
  std::replace_if(
      item.text.begin(), item.text.end(), [](const char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
}

bool encodeChanges(const std::vector<Item>& items, size_t& next, const size_t maxBytes, std::string& out) {
  out.clear();
  if (maxBytes < HEADER.size() + 1 + MAX_ID_BYTES + 3) return false;
  out.append(HEADER);
  out.push_back('\n');
  bool any = false;
  for (; next < items.size(); ++next) {
    const Item& item = items[next];
    if (!hasLocalChange(item) || !isValidId(item.id)) continue;
    if (out.size() + item.id.size() + 3 > maxBytes) break;
    out.append(item.id);
    out.push_back('\t');
    out.push_back(item.done ? '1' : '0');
    out.push_back('\n');
    any = true;
  }
  return any;
}

bool encodeEdits(const std::vector<Item>& items, size_t& next, const size_t maxBytes, std::string& out) {
  out.clear();
  if (maxBytes < HEADER.size() + 1 + EDIT_LINE_BYTES) return false;
  out.append(HEADER);
  out.push_back('\n');
  bool any = false;
  for (; next < items.size(); ++next) {
    const Item& item = items[next];
    if (!hasLocalEdit(item) || !isValidId(item.id)) continue;
    if (out.size() + EDIT_LINE_BYTES > maxBytes) break;
    out.append(item.created ? "N\t" : "E\t");
    out.append(item.id);
    out.push_back('\t');
    if (item.created) out.append(item.done ? "1\t" : "0\t");
    out.append(item.text, 0, MAX_TEXT_BYTES);
    out.push_back('\n');
    any = true;
  }
  return any;
}

std::string encodeSnapshot(const std::vector<Item>& items) {
  std::string out(HEADER);
  out.push_back('\n');
  for (const Item& item : items) {
    out.append(item.id);
    out.push_back('\t');
    out.push_back(item.done ? '1' : '0');
    out.push_back('\t');
    out.append(item.text);
    out.push_back('\n');
  }
  out.append(END_PREFIX);
  out.append(std::to_string(items.size()));
  out.push_back('\n');
  return out;
}

void SnapshotParser::reset() {
  items_.clear();
  line_.clear();
  line_.reserve(LINE_KEEP_BYTES);
  totalBytes_ = 0;
  itemLines_ = 0;
  headerSeen_ = false;
  ended_ = false;
  lineOverflow_ = false;
  truncated_ = false;
  error_ = Error::None;
}

bool SnapshotParser::feed(const char* data, const size_t len) {
  for (size_t i = 0; i < len && error_ == Error::None; ++i) {
    if (++totalBytes_ > MAX_SNAPSHOT_BYTES) {
      error_ = Error::TooLarge;
      break;
    }
    const char c = data[i];
    if (c == '\n') {
      endLine();
    } else if (line_.size() < LINE_KEEP_BYTES) {
      line_.push_back(c);
    } else {
      lineOverflow_ = true;
    }
  }
  return error_ == Error::None;
}

SnapshotParser::Error SnapshotParser::finish() {
  if (error_ != Error::None) return error_;
  if (!line_.empty() || lineOverflow_) endLine();
  if (error_ == Error::None && !ended_) error_ = Error::Incomplete;
  return error_;
}

void SnapshotParser::endLine() {
  dropTrailingCr(line_);
  if (!headerSeen_) {
    if (line_ == HEADER) {
      headerSeen_ = true;
    } else {
      error_ =
          line_.compare(0, HEADER_PREFIX.size(), HEADER_PREFIX) == 0 ? Error::UnsupportedVersion : Error::BadHeader;
    }
  } else if (ended_) {
    if (!line_.empty()) error_ = Error::BadEnd;
  } else if (line_.compare(0, END_PREFIX.size(), END_PREFIX) == 0) {
    ended_ = true;
    if (line_.substr(END_PREFIX.size()) != std::to_string(itemLines_)) error_ = Error::BadEnd;
  } else if (!line_.empty()) {
    ++itemLines_;
    parseItemLine();
  }
  line_.clear();
  lineOverflow_ = false;
}

void SnapshotParser::parseItemLine() {
  const size_t idEnd = line_.find('\t');
  if (idEnd == std::string::npos || idEnd + 2 >= line_.size() || line_[idEnd + 2] != '\t') return;
  const std::string_view id(line_.data(), idEnd);
  const char state = line_[idEnd + 1];
  if (!isValidId(id) || (state != '0' && state != '1')) return;
  if (findItem(items_, id)) return;
  if (items_.size() >= MAX_ITEMS) {
    truncated_ = true;
    return;
  }

  const char* text = line_.data() + idEnd + 3;
  int textLen = static_cast<int>(std::min(line_.size() - (idEnd + 3), MAX_TEXT_BYTES));
  // A cut or an overflowing line can end mid-character.
  textLen = utf8SafeTruncateBuffer(text, textLen);

  Item item;
  item.id.assign(id);
  item.text.assign(text, static_cast<size_t>(textLen));
  item.done = state == '1';
  item.syncedDone = item.done;
  items_.push_back(std::move(item));
}

bool adoptSnapshot(std::vector<Item>& local, std::vector<Item>&& remote, const bool editsSent) {
  for (Item& item : remote) item.syncedDone = item.done;
  bool allKept = true;
  if (!editsSent) {
    size_t pending = 0;
    for (Item& item : local) {
      const auto match =
          std::find_if(remote.begin(), remote.end(), [&item](const Item& other) { return other.id == item.id; });
      if (match == remote.end()) {
        if (item.created) ++pending;
      } else if (hasLocalEdit(item)) {
        match->text = std::move(item.text);
        match->edited = true;
        item.created = false;
      }
    }
    const size_t room = MAX_ITEMS - std::min(pending, MAX_ITEMS);
    // Items with a text written here stay: there are never more of both than local held.
    for (size_t i = remote.size(); i > 0 && remote.size() > room; --i) {
      if (remote[i - 1].edited) continue;
      remote.erase(remote.begin() + static_cast<std::ptrdiff_t>(i - 1));
      allKept = false;
    }
    for (Item& item : local) {
      if (item.created) remote.push_back(std::move(item));
    }
  }
  local = std::move(remote);
  return allKept;
}

}  // namespace todo
