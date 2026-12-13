#pragma once

#include <string>

// Text-first JWPUB (JW Library publication) loader.
//
// `load()` converts a `.jwpub` into a single plaintext file (`content.v2.txt`) in the book's
// cache directory: it extracts the nested SQLite database, then for every `Document` row
// streams the `Content` BLOB through decrypt + zlib-inflate, strips the HTML to text, and
// concatenates the result. The existing TXT reader then renders that file. Conversion runs once;
// reopening is instant because the file is reused.
//
// This is the first (text-only) integration. A later phase feeds the decrypted HTML into
// the EPUB layout engine for styled text, images and a navigable TOC. Interface mirrors
// `lib/Txt/Txt.h` so it slots into the reader dispatch the same way.
class Jwpub {
  std::string filepath;
  std::string cacheBasePath;
  std::string cachePath;
  std::string title;
  bool loaded = false;

  // Full conversion: outer ZIP -> manifest -> key -> inner ZIP -> .db -> per-Document
  // decrypt/inflate/strip -> content text file. Sets `title` from the manifest.
  bool convert(const char* unreadableNotice);

 public:
  explicit Jwpub(std::string path, std::string cacheBasePath);

  // `unreadableNotice` is written where an unreadable document's text stops, so the
  // reader shows where content is missing.
  bool load(const char* unreadableNotice);
  [[nodiscard]] const std::string& getPath() const { return filepath; }
  [[nodiscard]] const std::string& getCachePath() const { return cachePath; }
  // Path of the generated plaintext file the TXT reader renders.
  // Versioned so text cached by older firmware, which skipped large chapters, is rebuilt.
  [[nodiscard]] std::string getContentPath() const { return cachePath + "/content.v2.txt"; }
  [[nodiscard]] const std::string& getTitle() const { return title; }

  void setupCacheDir() const;
  bool clearCache() const;
};
