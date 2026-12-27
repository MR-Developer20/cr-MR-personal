#include "TodayLibrary.h"

#include <HalStorage.h>
#include <Logging.h>
#include <TrustedTime.h>

#include <cstdio>
#include <ctime>

#include "CrossPointState.h"

namespace today {
namespace {

// Only paths are kept, so this just bounds a folder full of matching names.
constexpr size_t MAX_FILES = 64;
constexpr size_t MAX_NAME_BYTES = 128;

}  // namespace

bible::Language language() {
  return APP_STATE.todayLanguage == static_cast<uint8_t>(bible::Language::Spanish) ? bible::Language::Spanish
                                                                                   : bible::Language::English;
}

void switchLanguage() {
  const auto other = language() == bible::Language::English ? bible::Language::Spanish : bible::Language::English;
  APP_STATE.todayLanguage = static_cast<uint8_t>(other);
  if (!APP_STATE.saveToFile()) LOG_ERR("TODAY", "Could not save the language");
}

char languageCode() { return language() == bible::Language::Spanish ? 'S' : 'E'; }

uint32_t localDateToday() {
  const int64_t now = trustedtime::trustedNow();
  if (now == 0) return 0;
  const time_t t = static_cast<time_t>(now);
  struct tm local{};
  if (!localtime_r(&t, &local)) return 0;
  return static_cast<uint32_t>((local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
}

std::string missingFileMessage(const char* format) {
  char message[128];
  snprintf(message, sizeof(message), format, languageCode(), languageCode());
  return message;
}

std::vector<std::string> findFiles(bool (*matches)(std::string_view name)) {
  std::vector<std::string> files;
  const std::string folder = std::string("/jwpub/") + languageCode();
  auto dir = Storage.open(folder.c_str());
  if (!dir || !dir.isDirectory()) return files;
  char name[MAX_NAME_BYTES];
  for (auto entry = dir.openNextFile(); entry && files.size() < MAX_FILES; entry = dir.openNextFile()) {
    entry.getName(name, sizeof(name));
    if (name[0] != '.' && !entry.isDirectory() && matches(name)) files.push_back(folder + "/" + name);
  }
  return files;
}

}  // namespace today
