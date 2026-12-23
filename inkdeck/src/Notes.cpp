#include "Notes.h"

#include <SDCardManager.h>
#include <strings.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace notes {

namespace {

std::string pathOf(const std::string& name) { return std::string(kDir) + "/" + name; }

std::string dirOf(const std::string& folder) { return folder.empty() ? std::string(kDir) : pathOf(folder); }

bool endsWith(const char* name, const char* suffix) {
  const size_t n = strlen(name);
  const size_t k = strlen(suffix);
  return n > k && name[0] != '.' && strcasecmp(name + n - k, suffix) == 0;
}

// FAT ignores case, so "ideas" -> "Ideas" finds its own old name in the way and
// has to go through `between`, a name that still shows up if power is cut there.
Result renamePath(const std::string& from, const std::string& to, const std::string& between) {
  if (from == to) return Result::Ok;
  if (strcasecmp(from.c_str(), to.c_str()) != 0) {
    if (SdMan.exists(to.c_str())) return Result::Exists;
    return SdMan.rename(from.c_str(), to.c_str()) ? Result::Ok : Result::Failed;
  }
  if (SdMan.exists(between.c_str())) return Result::Exists;
  if (!SdMan.rename(from.c_str(), between.c_str())) return Result::Failed;
  if (SdMan.rename(between.c_str(), to.c_str())) return Result::Ok;
  SdMan.rename(between.c_str(), from.c_str());
  return Result::Failed;
}

}  // namespace

std::vector<std::string> list(const std::string& folder) {
  std::vector<std::string> names;
  std::vector<std::string> recovered;
  SdMan.ensureDirectoryExists(kDir);
  const std::string base = dirOf(folder) + "/";
  FsFile dir = SdMan.open(dirOf(folder).c_str());
  if (!dir || !dir.isDirectory()) return names;
  FsFile entry;
  char name[128];
  size_t folders = 0;
  // Counted apart: folders are how a full note list gets sorted out, so they
  // must show even then.
  const auto room = [&] { return names.size() - folders < kMaxNotes; };
  while ((room() || folders < kMaxFolders) && entry.openNext(&dir, O_RDONLY)) {
    if (entry.getName(name, sizeof(name)) > 0) {
      if (entry.isDirectory()) {
        if (folder.empty() && name[0] != '.' && folders < kMaxFolders) {
          names.push_back(std::string(name) + "/");
          ++folders;
        }
      } else if (endsWith(name, ".md")) {
        if (room()) names.emplace_back(name);
      } else if (endsWith(name, ".md.bak")) {
        // A save cut off between its two renames left only the backup.
        name[strlen(name) - 4] = '\0';
        if (room() && !SdMan.exists((base + name).c_str())) recovered.emplace_back(name);
      }
    }
    entry.close();
  }
  dir.close();
  for (const std::string& note : recovered) {
    if (room() && SdMan.recoverWrittenFile((base + note).c_str())) names.push_back(note);
  }
  std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
    if (isFolder(a) != isFolder(b)) return isFolder(a);
    return strcasecmp(a.c_str(), b.c_str()) < 0;
  });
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

std::string newName(const std::string& folder) {
  const std::string prefix = folder.empty() ? "" : folder + "/";
  char name[24];
  for (int i = 1; i < 10000; ++i) {
    snprintf(name, sizeof(name), "Note %d.md", i);
    if (!SdMan.exists(pathOf(prefix + name).c_str())) return prefix + name;
  }
  return prefix + "Note.md";
}

Result renameNote(const std::string& from, const std::string& to) {
  const std::string source = pathOf(from);
  const std::string target = pathOf(to);
  // A backup left by an interrupted save belongs to its note: put it back
  // first, or it would later replace whatever has that name by then.
  if (!SdMan.recoverWrittenFile(source.c_str()) || !SdMan.recoverWrittenFile(target.c_str())) return Result::Failed;
  return renamePath(source, target, target.substr(0, target.size() - 3) + "~.md");
}

Result renameFolder(const std::string& from, const std::string& to) {
  return renamePath(pathOf(from), pathOf(to), pathOf(to) + "~");
}

Result createFolder(const std::string& name) {
  const std::string path = pathOf(name);
  if (SdMan.exists(path.c_str())) return Result::Exists;
  return SdMan.mkdir(path.c_str()) ? Result::Ok : Result::Failed;
}

bool removeNote(const std::string& name) {
  const std::string path = pathOf(name);
  // Folds a leftover backup into the note, or it would bring the note back.
  return SdMan.recoverWrittenFile(path.c_str()) && SdMan.remove(path.c_str());
}

bool removeFolder(const std::string& name) {
  const std::string path = pathOf(name);
  // An interrupted save can leave a "<note>.md.tmp" that the list never shows.
  std::vector<std::string> leftovers;
  FsFile dir = SdMan.open(path.c_str());
  FsFile entry;
  char file[128];
  while (dir && leftovers.size() < kMaxNotes && entry.openNext(&dir, O_RDONLY)) {
    if (!entry.isDirectory() && entry.getName(file, sizeof(file)) > 0 && endsWith(file, ".md.tmp")) {
      leftovers.push_back(path + "/" + file);
    }
    entry.close();
  }
  dir.close();
  for (const std::string& leftover : leftovers) SdMan.remove(leftover.c_str());
  return SdMan.rmdir(path.c_str());
}

}  // namespace notes
