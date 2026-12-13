#include "Notes.h"

#include <SDCardManager.h>
#include <strings.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace notes {

namespace {

std::string pathOf(const std::string& name) { return std::string(kDir) + "/" + name; }

bool endsWith(const char* name, const char* suffix) {
  const size_t n = strlen(name);
  const size_t k = strlen(suffix);
  return n > k && name[0] != '.' && strcasecmp(name + n - k, suffix) == 0;
}

}  // namespace

std::vector<std::string> list() {
  std::vector<std::string> names;
  std::vector<std::string> recovered;
  SdMan.ensureDirectoryExists(kDir);
  FsFile dir = SdMan.open(kDir);
  if (!dir || !dir.isDirectory()) return names;
  FsFile entry;
  char name[128];
  while (names.size() < kMaxNotes && entry.openNext(&dir, O_RDONLY)) {
    if (!entry.isDirectory() && entry.getName(name, sizeof(name)) > 0) {
      if (endsWith(name, ".md")) {
        names.emplace_back(name);
      } else if (endsWith(name, ".md.bak")) {
        // A save cut off between its two renames left only the backup.
        name[strlen(name) - 4] = '\0';
        if (!SdMan.exists(pathOf(name).c_str())) recovered.emplace_back(name);
      }
    }
    entry.close();
  }
  dir.close();
  for (const std::string& note : recovered) {
    if (names.size() < kMaxNotes && SdMan.recoverWrittenFile(pathOf(note).c_str())) names.push_back(note);
  }
  std::sort(names.begin(), names.end(),
            [](const std::string& a, const std::string& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
  return names;
}

LoadResult load(const std::string& name, inkdeck::TextBuffer& buffer) {
  const std::string path = pathOf(name);
  SdMan.recoverWrittenFile(path.c_str());  // finish a save a power cut interrupted
  FsFile file;
  if (!SdMan.openFileForRead("NOTES", path.c_str(), file)) return LoadResult::Failed;
  const uint64_t size = file.fileSize();
  if (size > inkdeck::TextBuffer::kCapacity) {
    file.close();
    return LoadResult::TooLarge;
  }
  const bool ok = buffer.load(static_cast<size_t>(size), [&](char* dest, const size_t n) {
    size_t got = 0;
    while (got < n) {
      const int r = file.read(dest + got, n - got);
      if (r <= 0) break;
      got += static_cast<size_t>(r);
    }
    return got;
  });
  file.close();
  return ok ? LoadResult::Ok : LoadResult::Failed;
}

bool save(const std::string& name, const inkdeck::TextBuffer& buffer) {
  SdMan.ensureDirectoryExists(kDir);
  const std::string path = pathOf(name);
  const std::string tmp = path + ".tmp";
  FsFile file;
  if (!SdMan.openFileForWrite("NOTES", tmp.c_str(), file)) return false;
  bool ok = file.write(buffer.data(), buffer.size()) == buffer.size() && file.sync();
  ok = file.close() && ok;
  ok = ok && SdMan.replaceFile(tmp.c_str(), path.c_str());
  if (!ok) SdMan.remove(tmp.c_str());
  return ok;
}

std::string newName() {
  char name[24];
  for (int i = 1; i < 10000; ++i) {
    snprintf(name, sizeof(name), "Note %d.md", i);
    if (!SdMan.exists(pathOf(name).c_str())) return name;
  }
  return "Note.md";
}

}  // namespace notes
