#include "Jwpub.h"

#include <Arduino.h>
#include <FsHelpers.h>
#include <HalMemory.h>
#include <HalStorage.h>
#include <InflateStream.h>
#include <Logging.h>
#include <Memory.h>
#include <MiniSqlite.h>
#include <ZipFile.h>

#include <cstdlib>
#include <cstring>
#include <string_view>

#include "BibleBooks.h"
#include "JwpubCrypto.h"
#include "JwpubHtmlSimplifier.h"
#include "JwpubManifest.h"

namespace {

// Documents whose decrypted+inflated HTML is far larger than any real article are skipped
// as a safety valve; nothing in a normal publication approaches this.
constexpr size_t MAX_DOC_INFLATED = 4 * 1024 * 1024;

// Streaming HTML → plain-text stripper. Fed inflated HTML in arbitrary chunks (tags and
// entities may straddle chunk boundaries), it appends readable text to `out`: tags are
// dropped, block-level boundaries become newlines, runs of whitespace collapse to a single
// space, and the common/numeric character entities are decoded to UTF-8.
class HtmlTextStripper {
 public:
  explicit HtmlTextStripper(std::string& out) : out_(out) {}

  void feed(const uint8_t* data, size_t len) {
    for (size_t i = 0; i < len; i++) {
      process(static_cast<char>(data[i]));
    }
  }

  // Flush a dangling, unterminated entity (rare, malformed input) as literal text.
  void finish() {
    if (inEntity_) {
      putChar('&');
      for (const char e : entity_) {
        putChar(e);
      }
      inEntity_ = false;
      entity_.clear();
    }
  }

 private:
  static bool isTagNameChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
  }
  static bool isEntityChar(char c) { return isTagNameChar(c) || c == '#'; }

  static bool isBlockTag(const std::string& t) {
    static const char* kBlock[] = {"p",          "div",   "br", "li",         "tr",      "td",      "th",
                                   "h1",         "h2",    "h3", "h4",         "h5",      "h6",      "ul",
                                   "ol",         "table", "hr", "blockquote", "section", "article", "figure",
                                   "figcaption", "dd",    "dt", "caption",    "header",  "footer"};
    for (const char* b : kBlock) {
      if (t == b) {
        return true;
      }
    }
    return false;
  }

  void process(char c) {
    if (inTag_) {
      inTagChar(c);
      return;
    }
    if (inEntity_) {
      inEntityChar(c);
      return;
    }
    if (c == '<') {
      inTag_ = true;
      tagNameDone_ = false;
      tagName_.clear();
      return;
    }
    if (c == '&') {
      inEntity_ = true;
      entity_.clear();
      return;
    }
    putChar(c);
  }

  void inTagChar(char c) {
    if (c == '>') {
      inTag_ = false;
      if (isBlockTag(tagName_)) {
        putNewline();
      }
      return;
    }
    if (!tagNameDone_) {
      if (c == '/' && tagName_.empty()) {
        return;  // closing-tag slash, keep collecting the name
      }
      if (isTagNameChar(c)) {
        tagName_.push_back(static_cast<char>(c | 0x20));  // lowercase
      } else {
        tagNameDone_ = true;  // name ended (attributes / whitespace follow)
      }
    }
  }

  void inEntityChar(char c) {
    if (c == ';') {
      emitEntity(entity_);
      inEntity_ = false;
      entity_.clear();
      return;
    }
    if (entity_.size() < 12 && isEntityChar(c)) {
      entity_.push_back(c);
      return;
    }
    // Malformed entity: emit what we have literally, then reprocess the current char.
    putChar('&');
    for (const char e : entity_) {
      putChar(e);
    }
    inEntity_ = false;
    entity_.clear();
    process(c);
  }

  void emitEntity(const std::string& name) {
    if (name.empty()) {
      return;
    }
    if (name[0] == '#') {  // numeric character reference
      uint32_t cp = 0;
      if (name.size() > 1 && (name[1] == 'x' || name[1] == 'X')) {
        for (size_t i = 2; i < name.size(); i++) {
          const char d = name[i];
          cp <<= 4;
          if (d >= '0' && d <= '9') {
            cp |= static_cast<uint32_t>(d - '0');
          } else if (d >= 'a' && d <= 'f') {
            cp |= static_cast<uint32_t>(10 + d - 'a');
          } else if (d >= 'A' && d <= 'F') {
            cp |= static_cast<uint32_t>(10 + d - 'A');
          } else {
            return;
          }
        }
      } else {
        for (size_t i = 1; i < name.size(); i++) {
          if (name[i] < '0' || name[i] > '9') {
            return;
          }
          cp = cp * 10 + static_cast<uint32_t>(name[i] - '0');
        }
      }
      putCodepoint(cp);
      return;
    }
    if (name == "amp") {
      putChar('&');
    } else if (name == "lt") {
      putChar('<');
    } else if (name == "gt") {
      putChar('>');
    } else if (name == "quot") {
      putChar('"');
    } else if (name == "apos") {
      putChar('\'');
    } else if (name == "nbsp") {
      putChar(' ');
    } else if (name == "mdash") {
      putCodepoint(0x2014);
    } else if (name == "ndash") {
      putCodepoint(0x2013);
    } else if (name == "hellip") {
      putCodepoint(0x2026);
    } else if (name == "rsquo") {
      putCodepoint(0x2019);
    } else if (name == "lsquo") {
      putCodepoint(0x2018);
    } else if (name == "rdquo") {
      putCodepoint(0x201D);
    } else if (name == "ldquo") {
      putCodepoint(0x201C);
    }
    // Unknown named entity: drop it (rare; avoids leaking raw &name; into the text).
  }

  void putChar(char c) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!atLineStart_) {
        pendingSpace_ = true;
      }
      return;
    }
    if (pendingSpace_) {
      out_.push_back(' ');
      pendingSpace_ = false;
    }
    out_.push_back(c);
    atLineStart_ = false;
  }

  void putNewline() {
    pendingSpace_ = false;
    if (!atLineStart_) {
      out_.push_back('\n');
      atLineStart_ = true;
    }
  }

  void putRawByte(uint8_t b) {
    if (pendingSpace_) {
      out_.push_back(' ');
      pendingSpace_ = false;
    }
    out_.push_back(static_cast<char>(b));
    atLineStart_ = false;
  }

  void putCodepoint(uint32_t cp) {
    if (cp == 0) {
      return;
    }
    if (cp < 0x80) {
      putChar(static_cast<char>(cp));
    } else if (cp < 0x800) {
      putRawByte(static_cast<uint8_t>(0xC0 | (cp >> 6)));
      putRawByte(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      putRawByte(static_cast<uint8_t>(0xE0 | (cp >> 12)));
      putRawByte(static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3F)));
      putRawByte(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
      putRawByte(static_cast<uint8_t>(0xF0 | (cp >> 18)));
      putRawByte(static_cast<uint8_t>(0x80 | ((cp >> 12) & 0x3F)));
      putRawByte(static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3F)));
      putRawByte(static_cast<uint8_t>(0x80 | (cp & 0x3F)));
    }
  }

  std::string& out_;
  bool inTag_ = false;
  bool tagNameDone_ = false;
  std::string tagName_;
  bool inEntity_ = false;
  std::string entity_;
  bool pendingSpace_ = false;
  bool atLineStart_ = true;
};

// Flush `buf` to `out` if it has grown past the threshold. Returns false on write failure.
bool flushIfLarge(HalFile& out, std::string& buf, size_t threshold) {
  if (buf.size() < threshold) {
    return true;
  }
  const bool ok = out.write(reinterpret_cast<const uint8_t*>(buf.data()), buf.size()) == buf.size();
  buf.clear();
  return ok;
}

// Find the first member of `zip` whose name ends in ".db" (case-insensitive).
std::string findDbMember(ZipFile& zip) {
  std::string found;
  zip.enumerateFilePaths([&found](std::string_view name) {
    if (!found.empty() || name.size() < 3) {
      return;
    }
    const std::string_view tail = name.substr(name.size() - 3);
    if (tail[0] == '.' && (tail[1] == 'd' || tail[1] == 'D') && (tail[2] == 'b' || tail[2] == 'B')) {
      found = std::string(name);
    }
  });
  return found;
}

// Database output that lets the idle task run: a Bible's extraction takes long enough to trip
// its watchdog.
class YieldingFile final : public Print {
 public:
  explicit YieldingFile(HalFile& file) : file_(file) {}
  using Print::write;
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* data, size_t len) override {
    sinceYield_ += len;
    if (sinceYield_ >= YIELD_BYTES) {
      sinceYield_ = 0;
      delay(1);
    }
    return file_.write(data, len);
  }

 private:
  static constexpr size_t YIELD_BYTES = 64 * 1024;
  HalFile& file_;
  size_t sinceYield_ = 0;
};

// Extract the .db of the `contents` archive that sits at [offset, offset + length) in
// `archivePath` (length 0: the whole file). Leaves no file behind on failure.
bool extractDbMember(const std::string& archivePath, uint32_t offset, uint32_t length, const std::string& dbPath) {
  ZipFile contents(archivePath, offset, length);
  const std::string dbMember = findDbMember(contents);
  if (dbMember.empty()) {
    LOG_ERR("JWPUB", "no .db inside contents");
    return false;
  }
  HalFile out;
  if (!Storage.openFileForWrite("JWPUB", dbPath, out)) {
    return false;
  }
  YieldingFile sink(out);
  const bool copied = contents.readFileToStream(dbMember.c_str(), sink, 4096);
  // Closing writes the last sector, so a failure there also means an incomplete file.
  if (!out.close() || !copied) {
    LOG_ERR("JWPUB", "failed to extract database");
    Storage.remove(dbPath.c_str());
    return false;
  }
  return true;
}

// Feeds one document's Content to InflateStream: reads the ciphertext from the database a
// piece at a time and decrypts each piece in place, so only `buf` is held in RAM.
struct ContentSource {
  MiniSqlite::Cursor::ColumnReader column;
  JwpubCrypto::CbcDecryptor aes;
  bool unreadable = false;  // bad ciphertext or padding
  bool readError = false;   // SD read failed
  // Multiple of the AES block size, so every piece is whole blocks.
  uint8_t buf[1024];

  static size_t fill(void* ctx, const uint8_t** data) {
    auto* self = static_cast<ContentSource*>(ctx);
    const size_t n = self->column.read(self->buf, sizeof(self->buf));
    if (n == 0) {
      self->readError |= !self->column.ok();
      return 0;
    }
    size_t plain = 0;
    if (!self->aes.update(self->buf, n, self->column.remaining() == 0, &plain)) {
      self->unreadable = true;
      return 0;
    }
    *data = self->buf;
    return plain;
  }
};
static_assert(JwpubCrypto::KEY_IV_SIZE == 32, "Jwpub.h declares the key buffer as 32 bytes");
static_assert(sizeof(ContentSource::buf) % 16 == 0, "pieces must be whole AES blocks");

enum class DocResult {
  Ok,
  Unreadable,  // the document's own data is bad: shown as the notice
  Abort,       // out of memory or SD error: may be temporary, so nothing is cached
};

// Decrypt and inflate one Content blob, passing the inflated bytes to `sink(data, len)`.
// A sink that returns false stops the read with Abort. The caller has checked that Content
// is a non-empty value.
template <typename Sink>
DocResult inflateContent(const MiniSqlite::Cursor& cur, int contentCol, const uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE],
                         InflateStream& inflate, Sink&& sink) {
  ContentSource src;
  if (!cur.openColumn(contentCol, src.column) || src.column.size() % 16 != 0) {
    return DocResult::Unreadable;
  }
  if (!src.aes.begin(keyIv)) {
    return DocResult::Abort;
  }
  if (!inflate.init(/*streaming=*/true)) {
    LOG_ERR("JWPUB", "inflate init OOM");
    return DocResult::Abort;
  }
  inflate.setFill(&ContentSource::fill, &src);
  inflate.setZlibWrapped();

  uint8_t chunk[1024];
  size_t docInflated = 0;
  DocResult result = DocResult::Unreadable;
  while (true) {
    size_t produced = 0;
    const InflateStream::Status status = inflate.readAtMost(chunk, sizeof(chunk), &produced);
    if (produced > 0) {
      if (!sink(chunk, produced)) {
        return DocResult::Abort;
      }
      docInflated += produced;
      if (docInflated > MAX_DOC_INFLATED) {  // runaway / zlib-bomb guard
        break;
      }
    }
    if (status == InflateStream::Status::Done) {
      result = src.unreadable ? DocResult::Unreadable : DocResult::Ok;
      break;
    }
    if (status == InflateStream::Status::Error || (status == InflateStream::Status::Ok && produced == 0)) {
      break;
    }
  }
  return src.readError ? DocResult::Abort : result;
}

// Decrypt, inflate and strip one document's Content into `buf`, flushing to `out` as it
// grows. The caller has checked that Content is a non-empty value.
DocResult appendDocumentText(const MiniSqlite::Cursor& cur, int contentCol,
                             const uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE], InflateStream& inflate, HalFile& out,
                             std::string& buf) {
  HtmlTextStripper stripper(buf);
  const DocResult result = inflateContent(cur, contentCol, keyIv, inflate, [&](const uint8_t* data, size_t len) {
    stripper.feed(data, len);
    return flushIfLarge(out, buf, 4096);
  });
  stripper.finish();
  return result;
}

// Read every Document, decrypt/inflate/strip its Content, and write the concatenated text
// to `outPath`. Where a document's data is unreadable, `unreadableNotice` is written after
// any of its text read before the failure.
// Returns true if at least one document was written.
bool writeContentText(const std::string& dbPath, const uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE],
                      const std::string& outPath, const char* unreadableNotice) {
  MiniSqlite db;
  if (!db.open(dbPath)) {
    return false;
  }
  MiniSqlite::TableInfo doc;
  if (!db.findTable("Document", doc)) {
    LOG_ERR("JWPUB", "no Document table in database");
    return false;
  }
  const int contentCol = doc.columnIndex("Content");
  const int titleCol = doc.columnIndex("Title");
  if (contentCol < 0) {
    LOG_ERR("JWPUB", "Document table has no Content column");
    return false;
  }

  HalFile out;
  if (!Storage.openFileForWrite("JWPUB", outPath, out)) {
    return false;
  }

  InflateStream inflate;  // one instance, reused across documents (allocations are retained)
  std::string buf;
  buf.reserve(8192);
  size_t docCount = 0;
  size_t failedCount = 0;

  MiniSqlite::Cursor cur = db.scan(doc.rootPage);
  while (cur.next()) {
    MiniSqlite::Cursor::ColumnReader content;
    if (!cur.openColumn(contentCol, content) || content.size() == 0) {
      continue;  // NULL or empty Content: nothing to show
    }

    // Optional plaintext document title as a heading line.
    if (titleCol >= 0) {
      std::string docTitle;
      if (cur.getText(titleCol, docTitle) && !docTitle.empty()) {
        buf += docTitle;
        buf.push_back('\n');
      }
    }

    const DocResult result = appendDocumentText(cur, contentCol, keyIv, inflate, out, buf);
    if (result == DocResult::Abort) {
      return false;
    }
    if (result == DocResult::Ok) {
      docCount++;
    } else {
      LOG_ERR("JWPUB", "document rowid=%lld unreadable", static_cast<long long>(cur.rowid()));
      buf += '\n';
      buf += unreadableNotice;
      failedCount++;
    }

    buf += "\n\n";  // blank line between documents
    if (out.write(reinterpret_cast<const uint8_t*>(buf.data()), buf.size()) != buf.size()) {
      return false;
    }
    buf.clear();
  }

  LOG_INF("JWPUB", "converted %zu documents, %zu unreadable", docCount, failedCount);
  return docCount > 0;
}

}  // namespace

Jwpub::Jwpub(std::string path, std::string cacheBasePath)
    : filepath(std::move(path)), cacheBasePath(std::move(cacheBasePath)) {
  cachePath = this->cacheBasePath + "/jwpub_" + std::to_string(std::hash<std::string>{}(filepath));
}

void Jwpub::setupCacheDir() const {
  if (!Storage.exists(cacheBasePath.c_str())) {
    Storage.mkdir(cacheBasePath.c_str());
  }
  if (!Storage.exists(cachePath.c_str())) {
    Storage.mkdir(cachePath.c_str());
  }
}

bool Jwpub::clearCache() const {
  if (!Storage.exists(cachePath.c_str())) {
    return true;
  }
  if (!Storage.removeDir(cachePath.c_str())) {
    LOG_ERR("JWPUB", "failed to clear cache: %s", cachePath.c_str());
    return false;
  }
  return true;
}

bool Jwpub::deriveKey(uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE]) {
  ZipFile outer(filepath);
  size_t manifestSize = 0;
  uint8_t* manifestRaw = outer.readFileToMemory("manifest.json", &manifestSize, /*trailingNullByte=*/true);
  if (!manifestRaw) {
    LOG_ERR("JWPUB", "no manifest.json in %s", filepath.c_str());
    return false;
  }
  const ScopedCleanup freeManifest{[manifestRaw] { free(manifestRaw); }};  // malloc'd by ZipFile

  JwpubManifest manifest;
  if (!manifest.parse(reinterpret_cast<const char*>(manifestRaw)) || !manifest.hasKeyMaterial()) {
    LOG_ERR("JWPUB", "manifest missing key-derivation fields");
    return false;
  }
  if (!manifest.title.empty()) {
    title = manifest.title;
  }
  return JwpubCrypto::deriveKeyIv(manifest.mepsLanguageIndex, manifest.symbol, manifest.year, manifest.issueTagNumber,
                                  keyIv);
}

bool Jwpub::extractDatabase(const std::string& dbPath) {
  setupCacheDir();
  // `contents` is normally stored uncompressed, so its database can be read in place.
  uint32_t contentsOffset = 0;
  uint32_t contentsLength = 0;
  if (ZipFile(filepath).getStoredRange("contents", &contentsOffset, &contentsLength)) {
    return extractDbMember(filepath, contentsOffset, contentsLength, dbPath);
  }

  const std::string contentsPath = cachePath + "/contents.zip";
  {
    ZipFile outer(filepath);
    HalFile out;
    if (!Storage.openFileForWrite("JWPUB", contentsPath, out)) {
      return false;
    }
    if (!outer.readFileToStream("contents", out, 4096)) {
      out.close();
      Storage.remove(contentsPath.c_str());
      LOG_ERR("JWPUB", "failed to extract inner contents");
      return false;
    }
  }
  const bool extracted = extractDbMember(contentsPath, 0, 0, dbPath);
  Storage.remove(contentsPath.c_str());  // the media and images are not used
  return extracted;
}

bool Jwpub::isDatabaseCurrent(const std::string& dbPath) const {
  HalFile source;
  HalFile stamp;
  uint32_t stampedSize = 0;
  return Storage.exists(dbPath.c_str()) && Storage.exists((dbPath + ".src").c_str()) &&
         Storage.openFileForRead("JWPUB", filepath, source) &&
         Storage.openFileForRead("JWPUB", dbPath + ".src", stamp) &&
         stamp.read(&stampedSize, sizeof(stampedSize)) == static_cast<int>(sizeof(stampedSize)) &&
         stampedSize == source.size();
}

bool Jwpub::ensureDatabase(const std::string& dbPath) {
  if (isDatabaseCurrent(dbPath)) {
    return true;
  }
  const std::string stampPath = dbPath + ".src";
  const std::string partPath = dbPath + ".part";
  // Removed first: an outdated copy would otherwise take card space during the extraction.
  Storage.remove(stampPath.c_str());
  Storage.remove(dbPath.c_str());
  if (!extractDatabase(partPath)) {
    return false;
  }
  if (!Storage.rename(partPath.c_str(), dbPath.c_str())) {
    Storage.remove(partPath.c_str());
    return false;
  }
  // Written last, so an interrupted extraction is repeated.
  HalFile source;
  HalFile stamp;
  if (Storage.openFileForRead("JWPUB", filepath, source) && Storage.openFileForWrite("JWPUB", stampPath, stamp)) {
    const uint32_t size = source.size();
    stamp.write(reinterpret_cast<const uint8_t*>(&size), sizeof(size));
  }
  return true;
}

bool Jwpub::convert(const char* unreadableNotice) {
  // 1. Outer ZIP → manifest.json → key/IV.
  uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE];
  if (!deriveKey(keyIv)) {
    return false;
  }

  // 2. Stage the inner `contents` ZIP, then extract the `.db` from it.
  const std::string dbPath = cachePath + "/pub.db";
  if (!extractDatabase(dbPath)) {
    return false;
  }

  // 3. Decrypt/inflate/strip every Document into the text file (atomic via .part).
  const std::string partPath = getContentPath() + ".part";
  const bool ok = writeContentText(dbPath, keyIv, partPath, unreadableNotice);
  Storage.remove(dbPath.c_str());
  if (!ok) {
    Storage.remove(partPath.c_str());
    return false;
  }
  Storage.remove(getContentPath().c_str());
  Storage.remove((cachePath + "/content.txt").c_str());  // pre-v2 text, which dropped large chapters
  if (!Storage.rename(partPath.c_str(), getContentPath().c_str())) {
    LOG_ERR("JWPUB", "failed to promote content text");
    Storage.remove(partPath.c_str());
    return false;
  }
  return true;
}

bool Jwpub::load(const char* unreadableNotice) {
  if (loaded) {
    return true;
  }
  if (!Storage.exists(filepath.c_str())) {
    LOG_ERR("JWPUB", "file does not exist: %s", filepath.c_str());
    return false;
  }

  // Fallback/fast-path title: the file name without folder or extension.
  {
    const size_t slash = filepath.find_last_of('/');
    std::string name = (slash == std::string::npos) ? filepath : filepath.substr(slash + 1);
    if (FsHelpers::hasJwpubExtension(name)) {
      name.resize(name.length() - 6);  // strip ".jwpub"
    }
    title = name;
  }

  if (Storage.exists(getContentPath().c_str())) {
    loaded = true;
    LOG_DBG("JWPUB", "reusing cached text for %s", filepath.c_str());
    return true;
  }

  if (!convert(unreadableNotice)) {
    LOG_ERR("JWPUB", "conversion failed for %s", filepath.c_str());
    return false;
  }
  loaded = true;
  return true;
}

namespace {

// The MepsDocumentId of the first paragraph link, "jwpub://p/E:2026601/", or 0.
int64_t linkedDocument(std::string_view html) {
  constexpr std::string_view PREFIX = "jwpub://p/";
  const size_t start = html.find(PREFIX);
  if (start == std::string_view::npos) return 0;
  const size_t colon = html.find(':', start + PREFIX.size());
  if (colon == std::string_view::npos || colon - start - PREFIX.size() > 4) return 0;
  int64_t id = 0;
  for (size_t i = colon + 1; i < html.size() && html[i] >= '0' && html[i] <= '9' && i - colon <= 12; ++i) {
    id = id * 10 + (html[i] - '0');
  }
  return id;
}

// A Watchtower's week is a few lines of the table of contents that link to the study
// article: reads the link, then that document.
bool readStudyArticle(MiniSqlite& db, const MiniSqlite::Cursor& week, const int contentCol, const uint8_t* keyIv,
                      InflateStream& inflate, std::string& html) {
  // Contents entries are a few hundred bytes. Study articles simplify to about 17 KB; the
  // reservation avoids regrowth copies and is checked because a failed one aborts.
  constexpr size_t MAX_CONTENTS_HTML = 4 * 1024;
  constexpr size_t MAX_ARTICLE_HTML = 28 * 1024;
  constexpr size_t HEAP_HEADROOM = 16 * 1024;

  std::string contents;
  contents.reserve(MAX_CONTENTS_HTML);
  DocResult result = inflateContent(week, contentCol, keyIv, inflate, [&contents](const uint8_t* data, size_t len) {
    if (contents.size() + len > MAX_CONTENTS_HTML) return false;
    contents.append(reinterpret_cast<const char*>(data), len);
    return true;
  });
  const int64_t document = result == DocResult::Ok ? linkedDocument(contents) : 0;
  std::string().swap(contents);
  MiniSqlite::TableInfo table;
  if (document == 0 || !db.findTable("Document", table)) {
    LOG_ERR("JWPUB", "no link to a study article");
    return false;
  }
  const int idCol = table.columnIndex("MepsDocumentId");
  const int bodyCol = table.columnIndex("Content");
  if (idCol < 0 || bodyCol < 0) return false;

  MiniSqlite::Cursor cur = db.scan(table.rootPage);
  int64_t id = 0;
  bool found = false;
  while (!found && cur.next()) {
    found = cur.getInt(idCol, id) && id == document;
  }
  if (!found || cur.isNull(bodyCol)) {
    LOG_ERR("JWPUB", "study article %lld not found", static_cast<long long>(document));
    return false;
  }

  const auto heap = HalMemory::getDefaultHeap();
  if (heap.largestBlockBytes <= MAX_ARTICLE_HTML || heap.freeBytes < MAX_ARTICLE_HTML + HEAP_HEADROOM) {
    LOG_ERR("JWPUB", "low heap for an article (%u bytes)", static_cast<unsigned>(MAX_ARTICLE_HTML));
    return false;
  }
  html.reserve(MAX_ARTICLE_HTML);
  JwpubHtmlSimplifier simplifier(html, MAX_ARTICLE_HTML);
  result = inflateContent(cur, bodyCol, keyIv, inflate, [&simplifier](const uint8_t* data, size_t len) {
    simplifier.feed(data, len);
    return simplifier.ok();
  });
  if (result != DocResult::Ok) {
    LOG_ERR("JWPUB", "study article %lld unreadable", static_cast<long long>(document));
    return false;
  }
  // Free the unused part: Today may hold this entry while it reads another file.
  if (HalMemory::getDefaultHeap().largestBlockBytes > html.size() + HEAP_HEADROOM) {
    std::string exact(html.data(), html.size());
    html.swap(exact);
  }
  return true;
}

}  // namespace

Jwpub::DatedResult Jwpub::findDatedEntry(const uint32_t date, DatedEntry& entry) {
  // Simplified entries are a few KB; the cap only stops a hostile file from filling the heap.
  constexpr size_t MAX_DATED_HTML = 32 * 1024;

  uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE];
  if (!deriveKey(keyIv)) {
    return DatedResult::Error;
  }
  // Kept between lookups: extracting the database is the slow step (~2 MB for a year).
  const std::string dbPath = cachePath + "/dated.db";
  if (!ensureDatabase(dbPath)) {
    return DatedResult::Error;
  }

  MiniSqlite db;
  MiniSqlite::TableInfo table;
  if (!db.open(dbPath) || !db.findTable("DatedText", table)) {
    LOG_ERR("JWPUB", "no DatedText table in %s", filepath.c_str());
    return DatedResult::None;
  }
  const int firstCol = table.columnIndex("FirstDateOffset");
  const int lastCol = table.columnIndex("LastDateOffset");
  const int contentCol = table.columnIndex("Content");
  if (firstCol < 0 || lastCol < 0 || contentCol < 0) {
    LOG_ERR("JWPUB", "DatedText table lacks date or content columns");
    return DatedResult::None;
  }

  // Pass 1 finds the row; pass 2 reads it, so no Content is read for rows we skip.
  int64_t chosenRowid = 0;
  bool found = false;
  bool covering = false;
  {
    MiniSqlite::Cursor cur = db.scan(table.rootPage);
    while (cur.next()) {
      int64_t first = 0;
      int64_t last = 0;
      if (!cur.getInt(firstCol, first) || !cur.getInt(lastCol, last) || first <= 0 || last < first) {
        continue;
      }
      if (static_cast<int64_t>(date) >= first && static_cast<int64_t>(date) <= last) {
        chosenRowid = cur.rowid();
        entry.firstDate = static_cast<uint32_t>(first);
        entry.lastDate = static_cast<uint32_t>(last);
        found = covering = true;
        break;
      }
      if (first > static_cast<int64_t>(date) && (!found || first < static_cast<int64_t>(entry.firstDate))) {
        chosenRowid = cur.rowid();
        entry.firstDate = static_cast<uint32_t>(first);
        entry.lastDate = static_cast<uint32_t>(last);
        found = true;
      }
    }
    if (!cur.ok()) {
      return DatedResult::Error;
    }
  }
  if (!found) {
    return DatedResult::None;
  }

  MiniSqlite::Cursor cur = db.scan(table.rootPage);
  bool positioned = false;
  while (!positioned && cur.next()) {
    positioned = cur.rowid() == chosenRowid;
  }
  if (!positioned || cur.isNull(contentCol)) {
    return DatedResult::Error;
  }
  entry.html.clear();
  InflateStream inflate;
  if (datedKindOf(std::string_view(filepath).substr(filepath.find_last_of('/') + 1)) == DatedKind::Watchtower) {
    if (!readStudyArticle(db, cur, contentCol, keyIv, inflate, entry.html)) {
      entry.html.clear();
      return DatedResult::Error;
    }
    return covering ? DatedResult::Covering : DatedResult::Upcoming;
  }
  JwpubHtmlSimplifier simplifier(entry.html, MAX_DATED_HTML);
  const DocResult result =
      inflateContent(cur, contentCol, keyIv, inflate, [&simplifier](const uint8_t* data, size_t len) {
        simplifier.feed(data, len);
        return simplifier.ok();
      });
  if (result != DocResult::Ok) {
    LOG_ERR("JWPUB", "dated entry rowid=%lld unreadable", static_cast<long long>(chosenRowid));
    entry.html.clear();
    return DatedResult::Error;
  }
  return covering ? DatedResult::Covering : DatedResult::Upcoming;
}

bool Jwpub::readBibleChapter(const uint8_t book, const uint8_t chapter, std::string& html) {
  // The longest chapter (Psalm 119) simplifies to about 20 KB. Reserving once avoids a
  // regrowth copy; the check is needed because a failed std::string allocation aborts.
  constexpr size_t MAX_CHAPTER_HTML = 24 * 1024;
  constexpr size_t HEAP_HEADROOM = 16 * 1024;

  html.clear();
  if (book < 1 || book > bible::BOOK_COUNT || chapter < 1 || chapter > bible::chapterCount(book)) {
    return false;
  }
  uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE];
  const std::string dbPath = getBibleDbPath();
  if (!deriveKey(keyIv) || !ensureDatabase(dbPath)) {
    return false;
  }

  MiniSqlite db;
  MiniSqlite::TableInfo table;
  if (!db.open(dbPath) || !db.findTable("BibleChapter", table)) {
    LOG_ERR("JWPUB", "no BibleChapter table in %s", filepath.c_str());
    return false;
  }
  // Rows are numbered through the whole Bible in book order; the columns confirm it.
  MiniSqlite::Cursor cur = db.scan(table.rootPage);
  int64_t rowBook = 0;
  int64_t rowChapter = 0;
  if (!cur.seek(bible::chapterIndex(book, chapter) + 1) || !cur.getInt(table.columnIndex("BookNumber"), rowBook) ||
      !cur.getInt(table.columnIndex("ChapterNumber"), rowChapter) || rowBook != book || rowChapter != chapter) {
    LOG_ERR("JWPUB", "chapter %u:%u not found", book, chapter);
    return false;
  }

  const auto heap = HalMemory::getDefaultHeap();
  if (heap.largestBlockBytes < MAX_CHAPTER_HTML || heap.freeBytes < MAX_CHAPTER_HTML + HEAP_HEADROOM) {
    LOG_ERR("JWPUB", "low heap for a chapter (%u bytes)", static_cast<unsigned>(MAX_CHAPTER_HTML));
    return false;
  }
  html.reserve(MAX_CHAPTER_HTML);

  InflateStream inflate;
  // PreContent holds book and psalm-division headings, PostContent a closing line.
  for (const char* column : {"PreContent", "Content", "PostContent"}) {
    const int col = table.columnIndex(column);
    if (cur.isNull(col)) {
      continue;
    }
    JwpubHtmlSimplifier simplifier(html, MAX_CHAPTER_HTML, JwpubHtmlSimplifier::Mode::Scripture);
    const DocResult result = inflateContent(cur, col, keyIv, inflate, [&simplifier](const uint8_t* data, size_t len) {
      simplifier.feed(data, len);
      return simplifier.ok();
    });
    if (result != DocResult::Ok) {
      LOG_ERR("JWPUB", "chapter %u:%u unreadable", book, chapter);
      html.clear();
      return false;
    }
  }
  // Free the unused part for the page layout. shrink_to_fit() does nothing without exceptions.
  if (HalMemory::getDefaultHeap().largestBlockBytes > html.size() + HEAP_HEADROOM) {
    std::string exact(html.data(), html.size());
    html.swap(exact);
  }
  return !html.empty();
}

bool Jwpub::isBibleName(std::string_view name) {
  return FsHelpers::hasJwpubExtension(name) && name.size() > 4 && (name[0] | 0x20) == 'n' && (name[1] | 0x20) == 'w' &&
         (name[2] | 0x20) == 't' && name[3] == '_';
}

Jwpub::DatedKind Jwpub::datedKindOf(std::string_view name) {
  if (!FsHelpers::hasJwpubExtension(name)) {
    return DatedKind::None;
  }
  const auto startsWith = [name](std::string_view prefix) {
    if (name.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); i++) {
      if ((name[i] | 0x20) != prefix[i]) return false;
    }
    return true;
  };
  const auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
  // "es" + two-digit year, so other "es..." names (e.g. "esv.jwpub") are not taken.
  if (startsWith("es") && name.size() > 4 && isDigit(name[2]) && isDigit(name[3])) {
    return DatedKind::DailyText;
  }
  if (startsWith("mwb")) {
    return DatedKind::MeetingWorkbook;
  }
  // "w_" keeps out other "w..." names, such as the public edition's "wp".
  if (startsWith("w") && name.size() > 2 && name[1] == '_') {
    return DatedKind::Watchtower;
  }
  return DatedKind::None;
}

uint32_t Jwpub::datedNameStart(std::string_view name) {
  const auto digits = [name](size_t pos, size_t count, uint32_t& out) {
    if (pos + count > name.size()) return false;
    out = 0;
    for (size_t i = pos; i < pos + count; i++) {
      if (name[i] < '0' || name[i] > '9') return false;
      out = out * 10 + static_cast<uint32_t>(name[i] - '0');
    }
    return true;
  };
  uint32_t value = 0;
  switch (datedKindOf(name)) {
    case DatedKind::DailyText:
      return digits(2, 2, value) ? (2000 + value) * 10000 + 101 : 0;
    case DatedKind::MeetingWorkbook:
    case DatedKind::Watchtower: {
      // The issue is the last "_YYYYMM" before the extension.
      const size_t underscore = name.rfind('_');
      if (underscore == std::string_view::npos || !digits(underscore + 1, 6, value)) return 0;
      uint32_t month = value % 100;
      if (month < 1 || month > 12) return 0;
      if (datedKindOf(name) == DatedKind::Watchtower) {
        // Studied from the second month after the issue's own.
        month += 2;
        value += month > 12 ? 100 - 10 : 2;
      }
      return value * 100 + 1;
    }
    case DatedKind::None:
      break;
  }
  return 0;
}
