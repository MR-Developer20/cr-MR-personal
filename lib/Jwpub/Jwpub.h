#pragma once

#include <cstdint>
#include <string>
#include <string_view>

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
  // Manifest -> key/IV. Sets `title` from the manifest.
  bool deriveKey(uint8_t keyIv[32]);
  // Extract the inner database to `dbPath` (through a temporary contents.zip in the cache).
  bool extractDatabase(const std::string& dbPath);
  // Databases kept between lookups. Each has a stamp file with the size of the .jwpub it came
  // from, so a replaced publication is extracted again.
  bool isDatabaseCurrent(const std::string& dbPath) const;
  bool ensureDatabase(const std::string& dbPath);
  [[nodiscard]] std::string getBibleDbPath() const { return cachePath + "/bible.db"; }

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

  // One entry of the publication's DatedText table (a daily text or a meeting week).
  struct DatedEntry {
    uint32_t firstDate = 0;  // YYYYMMDD, inclusive
    uint32_t lastDate = 0;   // YYYYMMDD, inclusive
    std::string html;        // simplified XHTML (see JwpubHtmlSimplifier)
  };
  // Dated publications the Today screen reads, recognised by file name:
  // es27_E.jwpub (daily text), mwb_E_202701.jwpub (meeting workbook) and w_E_202610.jwpub
  // (Watchtower study edition, studied from two months after its issue month).
  enum class DatedKind : uint8_t { None, DailyText, MeetingWorkbook, Watchtower };
  static DatedKind datedKindOf(std::string_view fileName);
  // First day the file name says it covers, as YYYYMMDD (es27 -> 20270101,
  // mwb_E_202701 -> 20270101), or 0 when the name has no date.
  static uint32_t datedNameStart(std::string_view fileName);
  enum class DatedResult : uint8_t { Covering, Upcoming, None, Error };
  // Find the entry whose date range covers `date` (YYYYMMDD); when none does, the
  // earliest one that starts after it (Upcoming). The database is extracted to the
  // cache once and kept there for later lookups. A Watchtower's entry is the week's study
  // article, which is what `html` then holds.
  DatedResult findDatedEntry(uint32_t date, DatedEntry& entry);

  // Bibles are recognised by file name: nwt_E.jwpub.
  static bool isBibleName(std::string_view fileName);
  // False when the next readBibleChapter() must first extract the ~33 MB database.
  [[nodiscard]] bool isBibleReady() const { return isDatabaseCurrent(getBibleDbPath()); }
  // Read one chapter as simplified XHTML, without its footnotes and cross-references.
  // `book` is 1-66 and `chapter` counts from 1.
  bool readBibleChapter(uint8_t book, uint8_t chapter, std::string& html);

  void setupCacheDir() const;
  bool clearCache() const;
};
