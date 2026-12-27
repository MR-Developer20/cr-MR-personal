#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Print.h"

// In-memory SD card: path -> bytes. Directories are entries with no bytes.
namespace fake {
// File bytes bypass operator new, so tests that watch allocations see only the code under test.
template <typename T>
struct MallocAllocator {
  using value_type = T;
  MallocAllocator() = default;
  template <typename U>
  MallocAllocator(const MallocAllocator<U>&) {}
  T* allocate(size_t n) { return static_cast<T*>(std::malloc(n * sizeof(T))); }
  void deallocate(T* p, size_t) { std::free(p); }
  bool operator==(const MallocAllocator&) const { return true; }
};
struct Node {
  bool directory = false;
  std::vector<uint8_t, MallocAllocator<uint8_t>> bytes;
};
inline std::map<std::string, std::shared_ptr<Node>> files;
// Reads of `failNode` that touch bytes [failBegin, failEnd) fail, like a bad SD sector.
inline std::shared_ptr<Node> failNode;
inline size_t failBegin = 0, failEnd = 0;
inline void reset() {
  files.clear();
  failNode.reset();
}
inline void add(const std::string& path, const std::string& bytes) {
  auto node = std::make_shared<Node>();
  node->bytes.assign(bytes.begin(), bytes.end());
  files[path] = node;
}
}  // namespace fake

class HalFile : public Print {
 public:
  std::shared_ptr<fake::Node> node;
  size_t pos = 0;

  explicit operator bool() const { return bool(node); }
  bool isOpen() const { return bool(node); }
  bool close() {
    node.reset();
    return true;
  }
  size_t size() const { return node ? node->bytes.size() : 0; }
  uint64_t fileSize64() const { return size(); }
  size_t position() const { return pos; }
  int available() const { return node ? static_cast<int>(size() - std::min(pos, size())) : 0; }
  bool seek(size_t offset) {
    if (!node || offset > size()) return false;
    pos = offset;
    return true;
  }
  bool seekSet(size_t offset) { return seek(offset); }
  bool seek64(uint64_t offset) { return seek(static_cast<size_t>(offset)); }
  bool seekCur(int64_t offset) { return seek(static_cast<size_t>(static_cast<int64_t>(pos) + offset)); }
  int read(void* out, size_t len) {
    if (!node) return -1;
    len = std::min(len, size() - std::min(pos, size()));
    if (node == fake::failNode && pos < fake::failEnd && pos + len > fake::failBegin) return -1;
    std::memcpy(out, node->bytes.data() + pos, len);
    pos += len;
    return static_cast<int>(len);
  }
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* data, size_t len) override {
    if (!node) return 0;
    node->bytes.resize(std::max(size(), pos + len));
    std::memcpy(node->bytes.data() + pos, data, len);
    pos += len;
    return len;
  }
};

class HalStorage {
 public:
  bool failNextDb = false;  // arm fake::failNode on the next extracted database
  static HalStorage& getInstance() {
    static HalStorage storage;
    return storage;
  }
  bool exists(const char* path) const { return fake::files.count(path) != 0; }
  bool mkdir(const char* path) {
    fake::add(path, "");
    fake::files[path]->directory = true;
    return true;
  }
  bool openFileForRead(const char*, const std::string& path, HalFile& file) {
    const auto it = fake::files.find(path);
    file = HalFile{};
    if (it == fake::files.end() || it->second->directory) return false;
    file.node = it->second;
    return true;
  }
  bool openFileForWrite(const char*, const std::string& path, HalFile& file) {
    fake::add(path, "");
    if (path.ends_with("/pub.db")) fake::failNode = failNextDb ? fake::files[path] : nullptr;
    file = HalFile{};
    file.node = fake::files[path];
    return true;
  }
  bool remove(const char* path) { return fake::files.erase(path) != 0; }
  bool removeDir(const char* path) {
    const std::string prefix = std::string(path) + "/";
    std::erase_if(fake::files, [&](const auto& e) { return e.first == path || e.first.starts_with(prefix); });
    return true;
  }
  bool rename(const char* from, const char* to) {
    const auto it = fake::files.find(from);
    if (it == fake::files.end() || exists(to)) return false;
    fake::files[to] = it->second;
    fake::files.erase(from);
    return true;
  }
};

#define Storage HalStorage::getInstance()
