#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// To-do list model and the text format the phone and the device exchange over BLE.
// docs/todo-ble-sync.md is the contract for the phone side.
namespace todo {

inline constexpr size_t MAX_ITEMS = 50;
inline constexpr size_t MAX_ID_BYTES = 16;
inline constexpr size_t MAX_TEXT_BYTES = 120;
// Largest value one GATT read or write carries (ATT attribute limit).
inline constexpr size_t ATT_VALUE_BYTES = 512;
// A snapshot larger than this is refused rather than buffered.
inline constexpr size_t MAX_SNAPSHOT_BYTES = 16384;
inline constexpr std::string_view HEADER = "CPTODO 1";
// A snapshot ends with "END <n>", n being the number of item lines sent, so a cut or
// repeated transfer is caught.
inline constexpr std::string_view END_PREFIX = "END ";

struct Item {
  std::string id;
  std::string text;
  bool done = false;
  // State at the last successful sync; a difference is a change made on the device.
  bool syncedDone = false;
  // Written on the device and not taken by the phone yet: a new item, or a new text.
  bool created = false;
  bool edited = false;
};

// 1-16 bytes of A-Z, a-z, 0-9, '-' or '_'.
bool isValidId(std::string_view id);

inline bool hasLocalChange(const Item& item) { return item.done != item.syncedDone; }
inline bool hasLocalEdit(const Item& item) { return item.created || item.edited; }
bool hasLocalEdits(const std::vector<Item>& items);

// The id of an item made on the device: 16 lower-case hex digits, the form the phone app uses.
// Empty when random is 0 or items already holds that id; the caller draws another number.
std::string newItemId(const std::vector<Item>& items, uint64_t random);
// Gives item a text typed on the device: tabs and line breaks become spaces, and it is cut to
// MAX_TEXT_BYTES at a character boundary.
void setLocalText(Item& item, std::string_view text);

// Writes one changes message (header plus "id\tstate" lines) of at most maxBytes into out,
// starting at items[next], and advances next past the items it covered. False when no
// change is left from next on.
bool encodeChanges(const std::vector<Item>& items, size_t& next, size_t maxBytes, std::string& out);
// The same for items written on the device: "N\tid\tstate\ttext" for a new one, "E\tid\ttext"
// for a new text. maxBytes must hold the header and one full line.
bool encodeEdits(const std::vector<Item>& items, size_t& next, size_t maxBytes, std::string& out);

// The snapshot text for items, as the phone sends it. Used by tests and as the reference
// encoding in the protocol document.
std::string encodeSnapshot(const std::vector<Item>& items);

// Parses a snapshot fed in arbitrary pieces. Item lines that are malformed, duplicate an id
// or come after MAX_ITEMS are skipped; text longer than MAX_TEXT_BYTES is cut at a character
// boundary.
class SnapshotParser {
 public:
  enum class Error { None, BadHeader, UnsupportedVersion, TooLarge, BadEnd, Incomplete };

  void reset();
  // False once the snapshot is known to be unusable; error() says why.
  bool feed(const char* data, size_t len);
  // True once the END line arrived: nothing more to read.
  bool ended() const { return ended_; }
  // Call after the last piece. A final line without a newline is accepted.
  Error finish();
  Error error() const { return error_; }
  bool truncated() const { return truncated_; }
  std::vector<Item>& items() { return items_; }

 private:
  void endLine();
  void parseItemLine();

  std::vector<Item> items_;
  std::string line_;
  size_t totalBytes_ = 0;
  size_t itemLines_ = 0;
  bool headerSeen_ = false;
  bool ended_ = false;
  bool lineOverflow_ = false;
  bool truncated_ = false;
  Error error_ = Error::None;
};

// Replaces local with the phone's list. editsSent: the phone took the device's edits, so the
// snapshot already holds them and every item counts as synced. Otherwise the items and texts
// written on the device exist nowhere else and stay, pending. False when phone items at the end
// had to give way to them (MAX_ITEMS).
bool adoptSnapshot(std::vector<Item>& local, std::vector<Item>&& remote, bool editsSent);

}  // namespace todo
