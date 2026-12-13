#pragma once

#include <cstddef>
#include <cstdint>

// Order and visibility of the Home menu entries, stored in CrossPointSettings.
// Entry ids are persisted: append new entries, never renumber.
namespace home_menu {

enum Entry : uint8_t {
  ENTRY_BROWSE = 0,
  ENTRY_LIBRARY,
  // Plugins when the plugin system is on, else OPDS when a server exists.
  ENTRY_SLOT,
  ENTRY_TRANSFER,
  ENTRY_TODO,
  ENTRY_TODAY,
  ENTRY_SETTINGS,
  ENTRY_COUNT
};

inline constexpr uint8_t COUNT = ENTRY_COUNT;

using Order = uint8_t[COUNT];

inline constexpr uint8_t ALL_BITS = static_cast<uint8_t>((1u << COUNT) - 1);

// Settings cannot be hidden: it is the only way back to this screen.
inline constexpr bool canHide(const uint8_t entry) { return entry != ENTRY_SETTINGS; }

inline constexpr uint8_t sanitizeHidden(const uint8_t hidden) {
  return static_cast<uint8_t>(hidden & ALL_BITS & ~(1u << ENTRY_SETTINGS));
}

inline void defaultOrder(Order& order) {
  for (uint8_t i = 0; i < COUNT; ++i) order[i] = i;
}

inline bool isDefaultOrder(const Order& order) {
  for (uint8_t i = 0; i < COUNT; ++i) {
    if (order[i] != i) return false;
  }
  return true;
}

// Parses a stored order ("0123456"): drops unknown and repeated ids, then
// appends missing ids in default order, so new entries show up at the end.
inline void parseOrder(const char* text, Order& order) {
  uint8_t used = 0;
  uint8_t count = 0;
  for (const char* p = text; p && *p && count < COUNT; ++p) {
    const int id = *p - '0';
    if (id < 0 || id >= COUNT || (used & (1u << id))) continue;
    used |= static_cast<uint8_t>(1u << id);
    order[count++] = static_cast<uint8_t>(id);
  }
  for (uint8_t id = 0; id < COUNT; ++id) {
    if (!(used & (1u << id))) order[count++] = id;
  }
}

// Writes COUNT digits plus a terminator.
inline void formatOrder(const Order& order, char (&text)[COUNT + 1]) {
  for (uint8_t i = 0; i < COUNT; ++i) text[i] = static_cast<char>('0' + order[i]);
  text[COUNT] = '\0';
}

// Swaps the entry at index with its neighbour in direction dir (+1/-1).
// Returns the entry's new index, unchanged at either end.
inline int moveEntry(Order& order, const int index, const int dir) {
  const int target = index + dir;
  if (index < 0 || index >= COUNT || target < 0 || target >= COUNT) return index;
  const uint8_t moved = order[index];
  order[index] = order[target];
  order[target] = moved;
  return target;
}

}  // namespace home_menu
