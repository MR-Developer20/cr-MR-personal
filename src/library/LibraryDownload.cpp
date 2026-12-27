#include "LibraryDownload.h"

#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>
#include <MD5Builder.h>

#include <cstring>
#include <string>

#include "network/HttpDownloader.h"

namespace librarydownload {
namespace {

// The link service answers about 1 KB for one file.
constexpr size_t MAX_ANSWER_BYTES = 4096;

bool fileMatches(const char* path, const jwlib::MediaLink& link) {
  HalFile file;
  if (!Storage.openFileForRead("LIB", path, file) || file.size() != link.size) return false;
  MD5Builder md5;
  md5.begin();
  uint8_t buffer[512];
  int n = 0;
  uint32_t blocks = 0;
  while ((n = file.read(buffer, sizeof(buffer))) > 0) {
    md5.add(buffer, static_cast<size_t>(n));
    // A few megabytes take seconds: let the idle task run.
    if (++blocks % 64 == 0) delay(1);
  }
  if (n < 0) return false;
  md5.calculate();
  return md5.toString().equalsIgnoreCase(link.md5);
}

}  // namespace

Result download(const jwlib::Publication& publication, const char language,
                const std::function<void(size_t, size_t)>& progress, const bool* cancel) {
  if (ESP.getFreeHeap() < HttpDownloader::MIN_TLS_FREE_HEAP ||
      ESP.getMaxAllocHeap() < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    LOG_ERR("LIB", "Low heap for download (%u free, %u max block)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    return Result::LowMemory;
  }

  jwlib::MediaLink link;
  {
    std::string answer;
    answer.reserve(MAX_ANSWER_BYTES);
    const bool fetched = HttpDownloader::fetchUrl(
        jwlib::mediaLinkUrl(publication, language), [&answer, cancel](const uint8_t* data, const size_t length) {
          if (answer.size() + length > MAX_ANSWER_BYTES || (cancel && *cancel)) return false;
          answer.append(reinterpret_cast<const char*>(data), length);
          return true;
        });
    if (cancel && *cancel) return Result::Cancelled;
    if (!fetched) {
      // The service answers 404, or 400 for a year it does not know.
      const int status = HttpDownloader::lastStatus();
      return status == 404 || status == 400 ? Result::NotAvailable : Result::Network;
    }
    if (!jwlib::parseMediaLink(answer.data(), answer.size(), language, link)) return Result::NotAvailable;
  }

  const std::string folder = std::string("/jwpub/") + language;
  if (!Storage.ensureDirectoryExists("/jwpub") || !Storage.ensureDirectoryExists(folder.c_str())) return Result::Card;
  const std::string path = folder + "/" + publication.fileName;
  // Checked under another name, so a bad download never replaces a good file.
  const std::string checking = path + ".new";
  switch (HttpDownloader::downloadToFile(link.url, checking, progress, cancel)) {
    case HttpDownloader::OK:
      break;
    case HttpDownloader::ABORTED:
      return Result::Cancelled;
    case HttpDownloader::FILE_ERROR:
      return Result::Card;
    default:
      return Result::Network;
  }
  if (!fileMatches(checking.c_str(), link)) {
    LOG_ERR("LIB", "%s does not match its checksum", publication.fileName);
    Storage.remove(checking.c_str());
    return Result::Damaged;
  }
  if (!Storage.replaceFile(checking.c_str(), path.c_str())) {
    Storage.remove(checking.c_str());
    return Result::Card;
  }
  return Result::Ok;
}

}  // namespace librarydownload
