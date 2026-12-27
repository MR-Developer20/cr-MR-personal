#pragma once

#include <JwCatalog.h>

#include <functional>

// Downloads one publication over Wi-Fi into /jwpub/<language>. Blocks the caller.
namespace librarydownload {

enum class Result : uint8_t {
  Ok,
  NotAvailable,  // not released yet
  Network,
  Card,
  Damaged,  // the size or checksum did not match
  LowMemory,
  Cancelled,
};

// `progress` is also where a caller sets `*cancel`.
Result download(const jwlib::Publication& publication, char language,
                const std::function<void(size_t done, size_t total)>& progress, const bool* cancel);

}  // namespace librarydownload
