#include "JwTransfer.h"

#include <cstring>

namespace jwlib {
namespace {

void putU32(uint8_t* out, const uint32_t value) {
  for (int i = 0; i < 4; ++i) out[i] = static_cast<uint8_t>(value >> (8 * i));
}

uint32_t getU32(const uint8_t* in) {
  uint32_t value = 0;
  for (int i = 3; i >= 0; --i) value = (value << 8) | in[i];
  return value;
}

bool takeLine(std::string_view& text, std::string_view& line) {
  const size_t end = text.find('\n');
  if (end == std::string_view::npos) return false;
  line = text.substr(0, end);
  text.remove_prefix(end + 1);
  return true;
}

bool parseNumber(const std::string_view text, const uint32_t base, uint32_t& out) {
  if (text.empty() || text.size() > 10) return false;
  uint64_t value = 0;
  for (const char c : text) {
    uint32_t digit = base;
    if (c >= '0' && c <= '9') digit = static_cast<uint32_t>(c - '0');
    if (c >= 'a' && c <= 'f') digit = static_cast<uint32_t>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') digit = static_cast<uint32_t>(c - 'A' + 10);
    if (digit >= base) return false;
    value = value * base + digit;
    if (value > UINT32_MAX) return false;
  }
  out = static_cast<uint32_t>(value);
  return true;
}

}  // namespace

size_t encodeRequest(const Op op, const uint32_t offset, const uint32_t length, const std::string_view name,
                     uint8_t* out) {
  size_t size = 0;
  out[size++] = static_cast<uint8_t>(op);
  if (op != Op::Received) {
    putU32(out + size, offset);
    putU32(out + size + 4, length);
    size += 8;
  }
  if (op != Op::ReadManifest) {
    const size_t n = name.size() < MAX_FILE_NAME ? name.size() : MAX_FILE_NAME - 1;
    memcpy(out + size, name.data(), n);
    size += n;
  }
  return size;
}

bool isValidFileName(const std::string_view name, char* language) {
  constexpr std::string_view extension = ".jwpub";
  if (name.size() >= MAX_FILE_NAME || name.size() <= extension.size() || !name.ends_with(extension)) return false;
  for (const char c : name) {
    const bool ok =
        (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
    if (!ok) return false;
  }
  if (name.front() == '.') return false;
  const size_t underscore = name.find('_');
  if (underscore == std::string_view::npos || underscore + 2 >= name.size()) return false;
  const char code = name[underscore + 1];
  const char after = name[underscore + 2];
  if ((code != 'E' && code != 'S') || (after != '_' && after != '.')) return false;
  if (language) *language = code;
  return true;
}

bool parseManifest(std::string_view text, ManifestFile* files, const size_t maxFiles, size_t& count) {
  count = 0;
  std::string_view line;
  if (!takeLine(text, line) || line != "CPLIB 1") return false;
  while (takeLine(text, line)) {
    if (line == "END") return true;
    const size_t first = line.find('\t');
    const size_t second = first == std::string_view::npos ? first : line.find('\t', first + 1);
    if (second == std::string_view::npos) return false;
    ManifestFile file;
    const std::string_view name = line.substr(second + 1);
    if (!parseNumber(line.substr(0, first), 10, file.size) ||
        !parseNumber(line.substr(first + 1, second - first - 1), 16, file.crc)) {
      return false;
    }
    if (count >= maxFiles || file.size == 0 || !isValidFileName(name, &file.language)) continue;
    memcpy(file.name, name.data(), name.size());
    files[count++] = file;
  }
  return false;
}

uint32_t crc32(uint32_t crc, const uint8_t* data, const size_t length) {
  // One table entry per half byte: small, and the card is the slow part anyway.
  static constexpr uint32_t TABLE[16] = {0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
                                         0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
                                         0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
  crc = ~crc;
  for (size_t i = 0; i < length; ++i) {
    crc ^= data[i];
    crc = (crc >> 4) ^ TABLE[crc & 0x0f];
    crc = (crc >> 4) ^ TABLE[crc & 0x0f];
  }
  return ~crc;
}

void Window::begin(const uint32_t offset, const uint32_t length, uint8_t* buffer) {
  offset_ = offset;
  length_ = length;
  buffer_ = buffer;
  received_ = 0;
  complete_ = false;
  broken_ = false;
}

void Window::feed(const uint8_t* frame, const size_t size) {
  if (complete_ || broken_ || !buffer_) return;
  if (size < DATA_HEADER_BYTES) {
    broken_ = true;
    return;
  }
  const uint32_t at = getU32(frame);
  const size_t bytes = size - DATA_HEADER_BYTES;
  // Until the first byte is in, other offsets are left over from the request before: after a
  // lost frame the rest of that answer is still arriving.
  if (at != offset_ && received_ == 0) return;
  if (at != offset_ + received_ || bytes > length_ - received_) {
    broken_ = true;
    return;
  }
  // An empty frame says there is nothing at this offset: the end.
  if (bytes == 0) {
    complete_ = true;
    return;
  }
  memcpy(buffer_ + received_, frame + DATA_HEADER_BYTES, bytes);
  received_ += bytes;
  complete_ = received_ == length_;
}

}  // namespace jwlib
