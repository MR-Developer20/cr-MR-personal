#include "TodoList.h"

#include <Utf8.h>

#include <algorithm>

namespace todo {

namespace {
// What a line keeps: the id, two tabs, the state, the longest text and room for one
// multi-byte character that the text cut may split.
constexpr size_t LINE_KEEP_BYTES = MAX_ID_BYTES + 3 + MAX_TEXT_BYTES + 3;
constexpr std::string_view HEADER_PREFIX = "CPTODO ";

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
  if (std::any_of(items_.begin(), items_.end(), [&id](const Item& item) { return item.id == id; })) return;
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

void adoptSnapshot(std::vector<Item>& local, std::vector<Item>&& remote) {
  local = std::move(remote);
  for (Item& item : local) item.syncedDone = item.done;
}

}  // namespace todo
