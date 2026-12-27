#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

// The Bluetooth file transfer between the companion app (peripheral) and the X4 (central),
// without the radio. docs/library-ble-transfer.md describes it.
namespace jwlib {

// Request operations, the first byte of a write to the request characteristic.
enum class Op : uint8_t { ReadManifest = 1, ReadFile = 2, Received = 3 };

constexpr size_t MAX_FILE_NAME = 40;                     // with the terminator
constexpr size_t MAX_REQUEST_BYTES = 9 + MAX_FILE_NAME;  // op, offset, length, name
constexpr size_t DATA_HEADER_BYTES = 4;                  // the little-endian offset
// What one read request asks for. The receiver holds one such window in RAM.
constexpr uint32_t WINDOW_BYTES = 4096;
constexpr size_t MAX_MANIFEST_FILES = 12;
constexpr size_t MAX_MANIFEST_BYTES = 1024;

// Returns the request's length. `out` holds MAX_REQUEST_BYTES. Received takes only a name.
size_t encodeRequest(Op op, uint32_t offset, uint32_t length, std::string_view name, uint8_t* out);

// A publication name that is safe to create under /jwpub/<language>: es27_E.jwpub,
// mwb_S_202701.jwpub. `language` receives 'E' or 'S'.
bool isValidFileName(std::string_view name, char* language = nullptr);

struct ManifestFile {
  uint32_t size = 0;
  uint32_t crc = 0;
  char name[MAX_FILE_NAME] = {};
  char language = 'E';
};

// "CPLIB 1\n", one "<size>\t<crc32 hex>\t<name>\n" per file, "END\n". False when the text
// is not a whole manifest of this version. Files with unusable names are skipped.
bool parseManifest(std::string_view text, ManifestFile* files, size_t maxFiles, size_t& count);

// CRC-32 (IEEE, as zlib). Start with 0 and feed pieces in order.
uint32_t crc32(uint32_t crc, const uint8_t* data, size_t length);

// Collects the notifications that answer one read request. A frame out of order or past the
// window marks it broken, and the request is made again.
class Window {
 public:
  // `buffer` holds `length` bytes.
  void begin(uint32_t offset, uint32_t length, uint8_t* buffer);
  void feed(const uint8_t* frame, size_t size);
  // Everything asked for is here, or the file or manifest ended.
  bool complete() const { return complete_; }
  bool broken() const { return broken_; }
  uint32_t received() const { return received_; }

 private:
  uint32_t offset_ = 0;
  uint32_t length_ = 0;
  uint32_t received_ = 0;
  uint8_t* buffer_ = nullptr;
  bool complete_ = false;
  bool broken_ = false;
};

}  // namespace jwlib
