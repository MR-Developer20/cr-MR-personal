#pragma once

#include <string>
#include <vector>

#include "TextBuffer.h"

// Markdown notes on the SD card, in one folder and its direct subfolders. A
// note is named by its path inside kDir: "Note 1.md" or "Ideas/Note 1.md".
namespace notes {

constexpr const char* kDir = "/InkDeck";

// What `folder` holds ("" is kDir itself): first at most kMaxFolders
// subfolders, each ending in '/' and only listed for kDir, then at most
// kMaxNotes .md files, both sorted by name. A note whose save was cut off
// between renames is restored from its .md.bak first. The names are heap
// strings, held only while the Writer is open.
constexpr size_t kMaxNotes = 200;
constexpr size_t kMaxFolders = 50;
std::vector<std::string> list(const std::string& folder);
inline bool isFolder(const std::string& entry) { return !entry.empty() && entry.back() == '/'; }
// The name of a list entry to show and edit: without the '/' or the ".md".
inline std::string baseName(const std::string& entry) {
  return entry.substr(0, entry.size() - (isFolder(entry) ? 1 : 3));
}

enum class LoadResult { Ok, TooLarge, Failed };
LoadResult load(const std::string& name, inkdeck::TextBuffer& buffer);

// Writes to "<name>.tmp", then swaps it in, so a power cut keeps the old copy.
bool save(const std::string& name, const inkdeck::TextBuffer& buffer);

// "Note 1.md", "Note 2.md", ...: the first name not in `folder`, with its path.
std::string newName(const std::string& folder);

enum class Result { Ok, Exists, Failed };
// Renames or moves a note. Never replaces another one.
Result renameNote(const std::string& from, const std::string& to);
Result renameFolder(const std::string& from, const std::string& to);
Result createFolder(const std::string& name);
bool removeNote(const std::string& name);
// False if the folder still holds anything.
bool removeFolder(const std::string& name);

}  // namespace notes
