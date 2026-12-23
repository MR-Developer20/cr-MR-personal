#pragma once

// An in-memory SD card for Notes.cpp: like FAT, it finds names in any case and
// refuses to rename onto an existing one, or to remove a folder with content.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

constexpr int O_RDONLY = 0;

struct FakeSdEntry {
  std::string path;  // in the case it was created with
  bool directory = false;
  std::string data;
};
using FakeSdTree = std::map<std::string, FakeSdEntry>;  // by lower-case path

inline std::string fakeSdKey(std::string path) {
  std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return std::tolower(c); });
  return path;
}

class FsFile {
 public:
  FsFile() = default;
  FsFile(FakeSdTree* tree, std::string key) : tree_(tree), key_(std::move(key)) {}

  explicit operator bool() const { return tree_ != nullptr; }
  bool isDirectory() const { return tree_ != nullptr && tree_->at(key_).directory; }
  bool openNext(FsFile* dir, int) {
    const std::string prefix = dir->key_ + "/";
    auto it = dir->tree_->upper_bound(dir->last_.empty() ? prefix : dir->last_);
    for (; it != dir->tree_->end() && it->first.compare(0, prefix.size(), prefix) == 0; ++it) {
      if (it->first.find('/', prefix.size()) != std::string::npos) continue;
      dir->last_ = it->first;
      *this = FsFile(dir->tree_, it->first);
      return true;
    }
    return false;
  }
  size_t getName(char* out, const size_t size) const {
    const std::string& path = tree_->at(key_).path;
    const std::string name = path.substr(path.rfind('/') + 1);
    if (name.size() >= size) return 0;
    std::memcpy(out, name.c_str(), name.size() + 1);
    return name.size();
  }
  uint64_t fileSize() const { return tree_->at(key_).data.size(); }
  int read(void* out, const size_t n) {
    const size_t got = tree_->at(key_).data.copy(static_cast<char*>(out), n, pos_);
    pos_ += got;
    return static_cast<int>(got);
  }
  size_t write(const void* data, const size_t n) {
    tree_->at(key_).data.append(static_cast<const char*>(data), n);
    return n;
  }
  bool sync() { return true; }
  bool close() {
    tree_ = nullptr;
    return true;
  }

 private:
  FakeSdTree* tree_ = nullptr;
  std::string key_;
  std::string last_;
  size_t pos_ = 0;
};

class SDCardManager {
 public:
  static SDCardManager& getInstance() {
    static SDCardManager card;
    return card;
  }

  FakeSdTree tree;
  void put(const std::string& path, const std::string& data) { tree[fakeSdKey(path)] = {path, false, data}; }
  std::string contentOf(const std::string& path) const {
    const auto it = tree.find(fakeSdKey(path));
    return it == tree.end() ? "<missing>" : it->second.data;
  }

  bool ensureDirectoryExists(const char* path) { return exists(path) || mkdir(path); }
  bool exists(const char* path) const { return tree.count(fakeSdKey(path)) > 0; }
  bool mkdir(const char* path) { return tree.insert({fakeSdKey(path), {path, true, ""}}).second; }
  FsFile open(const char* path) { return exists(path) ? FsFile(&tree, fakeSdKey(path)) : FsFile(); }
  bool remove(const char* path) { return tree.erase(fakeSdKey(path)) > 0; }
  bool rmdir(const char* path) { return !hasContent(path) && remove(path); }
  bool rename(const char* from, const char* to) {
    if (!exists(from) || exists(to)) return false;
    const std::string source = fakeSdKey(from);
    FakeSdTree moved;
    for (auto it = tree.begin(); it != tree.end();) {
      if (it->first != source && it->first.compare(0, source.size() + 1, source + "/") != 0) {
        ++it;
        continue;
      }
      FakeSdEntry entry = it->second;
      entry.path = to + entry.path.substr(source.size());
      moved[fakeSdKey(entry.path)] = entry;
      it = tree.erase(it);
    }
    tree.insert(moved.begin(), moved.end());
    return true;
  }
  bool openFileForRead(const char*, const char* path, FsFile& file) {
    file = open(path);
    return static_cast<bool>(file);
  }
  bool openFileForWrite(const char*, const char* path, FsFile& file) {
    put(path, "");
    return openFileForRead("", path, file);
  }

  // The same steps as the SDK's SDCardManager.cpp.
  bool recoverWrittenFile(const char* path) {
    const std::string backup = std::string(path) + ".bak";
    if (!exists(backup.c_str())) return true;
    return (!exists(path) || remove(path)) && rename(backup.c_str(), path);
  }
  bool replaceFile(const char* tmp, const char* path) {
    if (!recoverWrittenFile(path)) return false;
    const std::string backup = std::string(path) + ".bak";
    if (exists(path) && !rename(path, backup.c_str())) return false;
    if (!rename(tmp, path)) return false;
    remove(backup.c_str());
    return true;
  }

 private:
  bool hasContent(const std::string& path) const {
    const std::string prefix = fakeSdKey(path) + "/";
    const auto it = tree.lower_bound(prefix);
    return it != tree.end() && it->first.compare(0, prefix.size(), prefix) == 0;
  }
};

#define SdMan SDCardManager::getInstance()
