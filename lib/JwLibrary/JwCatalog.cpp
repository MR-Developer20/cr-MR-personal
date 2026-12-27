#include "JwCatalog.h"

#include <ArduinoJson.h>

#include <cstdio>
#include <cstring>

namespace jwlib {
namespace {

// Days since 1970-01-01 and back, for the proleptic Gregorian calendar.
int32_t daysFromCivil(int32_t y, const unsigned m, const unsigned d) {
  y -= m <= 2;
  const int32_t era = y / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int32_t>(doe) - 719468;
}

void civilFromDays(int32_t z, int32_t& y, unsigned& m) {
  z += 719468;
  const int32_t era = z / 146097;
  const unsigned doe = static_cast<unsigned>(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  m = mp < 10 ? mp + 3 : mp - 9;
  y = static_cast<int32_t>(yoe) + era * 400 + (m <= 2);
}

// Months counted from year 0, so adding and stepping back cross years correctly.
struct Month {
  int32_t index;
  int32_t year() const { return index / 12; }
  unsigned month() const { return static_cast<unsigned>(index % 12) + 1; }
};

// The month of the Monday that starts the week of `date`. Meeting issues are cut at weeks:
// the first days of a month can still belong to the issue before.
Month weekMonth(const int32_t year, const unsigned month, const unsigned day) {
  const int32_t days = daysFromCivil(year, month, day);
  // 1970-01-01 was a Thursday, three days after a Monday.
  const int32_t monday = days - (days + 3) % 7;
  int32_t y = 0;
  unsigned m = 0;
  civilFromDays(monday, y, m);
  return Month{y * 12 + static_cast<int32_t>(m) - 1};
}

}  // namespace

bool publicationFor(const Slot slot, const uint32_t date, const char language, Publication& out) {
  const int32_t year = static_cast<int32_t>(date / 10000);
  const unsigned month = date / 100 % 100;
  const unsigned day = date % 100;
  if (year < 2000 || year > 2098 || month < 1 || month > 12 || day < 1 || day > 31) return false;
  const bool next = slot == Slot::DailyNext || slot == Slot::MidweekNext || slot == Slot::WeekendNext;
  out = Publication{};

  if (slot == Slot::DailyCurrent || slot == Slot::DailyNext) {
    const unsigned yy = static_cast<unsigned>(year - 2000 + (next ? 1 : 0));
    out.year = static_cast<uint16_t>(2000 + yy);
    snprintf(out.pub, sizeof(out.pub), "es%02u", yy % 100);
    snprintf(out.fileName, sizeof(out.fileName), "es%02u_%c.jwpub", yy % 100, language);
    return true;
  }

  const Month week = weekMonth(year, month, day);
  Month issue = week;
  const bool midweek = slot == Slot::MidweekCurrent || slot == Slot::MidweekNext;
  if (midweek) {
    // Two-month issues that start in odd months (January is index 0 of its year).
    issue.index -= issue.index % 2;
    if (next) issue.index += 2;
  } else {
    // A study issue is studied from the second month after its own.
    issue.index -= 2;
    if (next) issue.index += 1;
  }
  out.year = static_cast<uint16_t>(issue.year());
  out.month = static_cast<uint8_t>(issue.month());
  snprintf(out.pub, sizeof(out.pub), "%s", midweek ? "mwb" : "w");
  snprintf(out.issue, sizeof(out.issue), "%04u%02u", out.year % 10000u, out.month % 100u);
  snprintf(out.fileName, sizeof(out.fileName), "%s_%c_%s.jwpub", out.pub, language, out.issue);
  return true;
}

std::string mediaLinkUrl(const Publication& publication, const char language) {
  std::string url = "https://b.jw-cdn.org/apis/pub-media/GETPUBMEDIALINKS?output=json&pub=";
  url += publication.pub;
  url += "&issue=";
  url += publication.issue;
  url += "&fileformat=JWPUB&alllangs=0&langwritten=";
  url += language;
  return url;
}

bool parseMediaLink(const char* json, const size_t length, const char language, MediaLink& out) {
  const char key[2] = {language, '\0'};
  // The filter keeps the document to the three values used.
  JsonDocument filter;
  JsonObject wanted = filter["files"][key]["JWPUB"].add<JsonObject>();
  wanted["filesize"] = true;
  wanted["file"]["url"] = true;
  wanted["file"]["checksum"] = true;
  JsonDocument document;
  if (deserializeJson(document, json, length, DeserializationOption::Filter(filter))) return false;
  const JsonObjectConst file = document["files"][key]["JWPUB"][0];
  const char* url = file["file"]["url"];
  const char* md5 = file["file"]["checksum"];
  const uint32_t size = file["filesize"] | 0u;
  if (!url || !md5 || size == 0 || strncmp(url, "https://", 8) != 0 || strlen(md5) != 32) return false;
  out.url = url;
  out.size = size;
  memcpy(out.md5, md5, 33);
  return true;
}

}  // namespace jwlib
