#pragma once

#include <string>
#include <vector>

#include "TextBuffer.h"

// Markdown notes on the SD card, all in one folder.
namespace notes {

constexpr const char* kDir = "/InkDeck";

// The .md files in kDir, sorted by name (at most kMaxNotes). A note whose
// save was cut off between renames is restored from its .md.bak first. The
// names are heap strings, held only while the Writer is open.
constexpr size_t kMaxNotes = 200;
std::vector<std::string> list();

enum class LoadResult { Ok, TooLarge, Failed };
LoadResult load(const std::string& name, inkdeck::TextBuffer& buffer);

// Writes to "<name>.tmp", then swaps it in, so a power cut keeps the old copy.
bool save(const std::string& name, const inkdeck::TextBuffer& buffer);

// "Note 1.md", "Note 2.md", ...: the first name not on the card.
std::string newName();

}  // namespace notes
