#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Which publications the Today screens use on a given date, and how to ask the publisher's
// link service for them. The companion app has the same rules (LibraryCore).
namespace jwlib {

// Library rows: current and next of each kind.
enum class Slot : uint8_t {
  DailyCurrent,
  DailyNext,
  MidweekCurrent,
  MidweekNext,
  WeekendCurrent,
  WeekendNext,
};
constexpr int SLOT_COUNT = 6;

struct Publication {
  char pub[6] = {};        // link service "pub": es27, mwb or w
  char issue[7] = {};      // YYYYMM, empty for the daily text
  char fileName[24] = {};  // as on the card: mwb_E_202701.jwpub
  uint16_t year = 0;
  uint8_t month = 0;  // 0 for the daily text
};

// `date` is YYYYMMDD and `language` 'E' or 'S'. False for a date that is not one.
bool publicationFor(Slot slot, uint32_t date, char language, Publication& out);

std::string mediaLinkUrl(const Publication& publication, char language);

struct MediaLink {
  std::string url;
  uint32_t size = 0;
  char md5[33] = {};  // lower-case hex
};

// The link service's answer. False when it has no usable https file for `language`.
bool parseMediaLink(const char* json, size_t length, char language, MediaLink& out);

}  // namespace jwlib
