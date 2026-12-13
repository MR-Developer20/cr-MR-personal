#include <MiniSqlite.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

// Builds small SQLite files by hand so each test can corrupt one exact field.
namespace {

constexpr uint32_t PAGE = 512;
constexpr const char* PATH = "/pub.db";

using Bytes = std::vector<uint8_t>;

Bytes varint(uint64_t v) {
  Bytes out;
  if (v > 0x00ffffffffffffffULL) {
    out.push_back(static_cast<uint8_t>(v));
    v >>= 8;
    for (int i = 0; i < 8; i++) {
      out.insert(out.begin(), static_cast<uint8_t>((v & 0x7f) | 0x80));
      v >>= 7;
    }
    return out;
  }
  out.push_back(static_cast<uint8_t>(v & 0x7f));
  v >>= 7;
  while (v) {
    out.insert(out.begin(), static_cast<uint8_t>((v & 0x7f) | 0x80));
    v >>= 7;
  }
  return out;
}

struct Value {
  uint64_t serial;
  Bytes body;
};
Value nullValue() { return {0, {}}; }
Value intValue(uint8_t v) { return {1, {v}}; }
Value text(const std::string& s) { return {13 + 2 * s.size(), Bytes(s.begin(), s.end())}; }
Value blob(const Bytes& b) { return {12 + 2 * b.size(), b}; }

Bytes record(const std::vector<Value>& values) {
  Bytes types;
  for (const Value& v : values) {
    const Bytes t = varint(v.serial);
    types.insert(types.end(), t.begin(), t.end());
  }
  Bytes out = varint(types.size() + 1);  // fits in one byte for these tests
  out.insert(out.end(), types.begin(), types.end());
  for (const Value& v : values) out.insert(out.end(), v.body.begin(), v.body.end());
  return out;
}

void putU16(Bytes& b, size_t at, uint32_t v) {
  b[at] = static_cast<uint8_t>(v >> 8);
  b[at + 1] = static_cast<uint8_t>(v);
}
void putU32(Bytes& b, size_t at, uint32_t v) {
  for (int i = 0; i < 4; i++) b[at + i] = static_cast<uint8_t>(v >> (24 - 8 * i));
}

struct Db {
  Bytes file;
  explicit Db(uint32_t pages) : file(pages * PAGE, 0) {
    const char magic[] = "SQLite format 3";
    std::copy(magic, magic + 16, file.begin());
    putU16(file, 16, PAGE);
    file[18] = file[19] = 1;
    file[21] = 64;
    file[22] = file[23] = 32;
    putU32(file, 28, pages);
    putU32(file, 44, 4);
    putU32(file, 56, 1);
  }
  size_t base(uint32_t page) const { return static_cast<size_t>(page - 1) * PAGE; }
  size_t hdr(uint32_t page) const { return base(page) + (page == 1 ? 100 : 0); }

  // Leaf table page holding (rowid, payload) cells, packed from the page end. Payloads
  // larger than the local limit spill into overflow pages starting at firstOverflow.
  void leaf(uint32_t page, const std::vector<std::pair<int64_t, Bytes>>& rows, uint32_t firstOverflow = 0) {
    const size_t h = hdr(page);
    file[h] = 0x0d;
    putU16(file, h + 3, static_cast<uint32_t>(rows.size()));
    size_t end = base(page) + PAGE;
    for (size_t i = 0; i < rows.size(); i++) {
      const Bytes& payload = rows[i].second;
      Bytes cell = varint(payload.size());
      const Bytes rid = varint(static_cast<uint64_t>(rows[i].first));
      cell.insert(cell.end(), rid.begin(), rid.end());
      const uint32_t U = PAGE, X = U - 35;
      if (payload.size() <= X) {
        cell.insert(cell.end(), payload.begin(), payload.end());
      } else {
        const uint32_t M = ((U - 12) * 32 / 255) - 23;
        const uint32_t K = M + static_cast<uint32_t>((payload.size() - M) % (U - 4));
        const uint32_t local = K <= X ? K : M;
        cell.insert(cell.end(), payload.begin(), payload.begin() + local);
        cell.resize(cell.size() + 4);
        putU32(cell, cell.size() - 4, firstOverflow);
        size_t at = local;
        uint32_t ov = firstOverflow;
        while (at < payload.size()) {
          const size_t n = std::min<size_t>(U - 4, payload.size() - at);
          std::copy(payload.begin() + at, payload.begin() + at + n, file.begin() + base(ov) + 4);
          at += n;
          putU32(file, base(ov), at < payload.size() ? ov + 1 : 0);
          ov++;
        }
      }
      end -= cell.size();
      std::copy(cell.begin(), cell.end(), file.begin() + end);
      putU16(file, h + 8 + 2 * i, static_cast<uint32_t>(end - base(page)));
    }
    putU16(file, h + 5, static_cast<uint32_t>(end - base(page)));
  }

  // Interior table page: each child is (left child page, key); rightPtr is the last child.
  void interior(uint32_t page, const std::vector<uint32_t>& children, uint32_t rightPtr) {
    const size_t h = hdr(page);
    file[h] = 0x05;
    putU16(file, h + 3, static_cast<uint32_t>(children.size()));
    putU32(file, h + 8, rightPtr);
    size_t end = base(page) + PAGE;
    for (size_t i = 0; i < children.size(); i++) {
      end -= 5;
      putU32(file, end, children[i]);
      file[end + 4] = static_cast<uint8_t>(i + 1);  // integer key varint
      putU16(file, h + 12 + 2 * i, static_cast<uint32_t>(end - base(page)));
    }
    putU16(file, h + 5, static_cast<uint32_t>(end - base(page)));
  }

  // Schema row for the Document table rooted at `root`.
  void schema(uint32_t root) {
    const std::string sql = "CREATE TABLE Document (DocumentId INTEGER PRIMARY KEY, Title TEXT, Content BLOB)";
    leaf(1, {{1, record({text("table"), text("Document"), text("Document"), intValue(static_cast<uint8_t>(root)),
                         text(sql)})}});
  }

  void install() const {
    fake::files.clear();
    fake::add(PATH, std::string(file.begin(), file.end()));
  }
};

Bytes docRow(const std::string& title, const Bytes& content) {
  return record({nullValue(), text(title), blob(content)});
}

std::vector<std::string> scanTitles(MiniSqlite& db, uint32_t root, bool* ok) {
  std::vector<std::string> titles;
  MiniSqlite::Cursor c = db.scan(root);
  while (c.next()) {
    std::string t;
    c.getText(1, t);
    titles.push_back(t);
  }
  *ok = c.ok();
  return titles;
}

TEST(MiniSqliteTest, ReadsTableColumnsAndRows) {
  Db db(2);
  db.schema(2);
  db.leaf(2, {{1, docRow("One", {1, 2, 3})}, {2, docRow("Two", {})}});
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::TableInfo info;
  ASSERT_TRUE(sql.findTable("document", info));
  EXPECT_EQ(info.rootPage, 2u);
  ASSERT_EQ(info.columns.size(), 3u);
  EXPECT_EQ(info.rowidAlias, 0);
  EXPECT_EQ(info.columnIndex("content"), 2);

  MiniSqlite::Cursor c = sql.scan(info.rootPage);
  ASSERT_TRUE(c.next());
  EXPECT_EQ(c.rowid(), 1);
  EXPECT_TRUE(c.isNull(0));
  std::string title;
  ASSERT_TRUE(c.getText(1, title));
  EXPECT_EQ(title, "One");
  size_t size = 0;
  auto bytes = c.getColumnBytes(2, &size);
  ASSERT_TRUE(bytes);
  ASSERT_EQ(size, 3u);
  EXPECT_EQ(bytes[2], 3);
  ASSERT_TRUE(c.next());
  EXPECT_EQ(c.rowid(), 2);
  EXPECT_FALSE(c.next());
  EXPECT_TRUE(c.ok());
}

TEST(MiniSqliteTest, ReadsBlobAcrossOverflowPages) {
  Bytes content(1500);
  for (size_t i = 0; i < content.size(); i++) content[i] = static_cast<uint8_t>(i * 7);
  Db db(6);
  db.schema(2);
  db.leaf(2, {{1, docRow("Big", content)}}, 3);
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  ASSERT_TRUE(c.next());
  size_t size = 0;
  auto bytes = c.getColumnBytes(2, &size);
  ASSERT_TRUE(bytes);
  ASSERT_EQ(size, content.size());
  EXPECT_TRUE(std::equal(content.begin(), content.end(), bytes.get()));
}

TEST(MiniSqliteTest, ColumnReaderStreamsBlobAcrossOverflowPages) {
  Bytes content(1500);
  for (size_t i = 0; i < content.size(); i++) content[i] = static_cast<uint8_t>(i * 7);
  Db db(6);
  db.schema(2);
  db.leaf(2, {{1, docRow("Big", content)}}, 3);
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  ASSERT_TRUE(c.next());
  MiniSqlite::Cursor::ColumnReader reader;
  ASSERT_TRUE(c.openColumn(2, reader));
  ASSERT_EQ(reader.size(), content.size());
  // An odd piece size makes reads straddle the local part and every overflow page boundary.
  Bytes out;
  uint8_t piece[37];
  size_t n;
  while ((n = reader.read(piece, sizeof(piece))) > 0) out.insert(out.end(), piece, piece + n);
  EXPECT_TRUE(reader.ok());
  EXPECT_EQ(reader.remaining(), 0u);
  EXPECT_EQ(out, content);
}

TEST(MiniSqliteTest, ColumnReaderRefusesNonByteColumns) {
  Db db(2);
  db.schema(2);
  db.leaf(2, {{1, docRow("One", {1})}});
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  ASSERT_TRUE(c.next());
  MiniSqlite::Cursor::ColumnReader reader;
  EXPECT_FALSE(c.openColumn(0, reader));  // NULL (rowid alias)
  EXPECT_FALSE(c.openColumn(9, reader));  // out of range
  uint8_t b;
  EXPECT_EQ(reader.read(&b, 1), 0u);
}

TEST(MiniSqliteTest, WalksInteriorPagesInOrder) {
  Db db(4);
  db.schema(2);
  db.interior(2, {3}, 4);
  db.leaf(3, {{1, docRow("A", {})}});
  db.leaf(4, {{2, docRow("B", {})}});
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  bool ok = false;
  EXPECT_EQ(scanTitles(sql, 2, &ok), (std::vector<std::string>{"A", "B"}));
  EXPECT_TRUE(ok);
}

TEST(MiniSqliteTest, RefusesTextLongerThanItsRecord) {
  Db db(2);
  db.schema(2);
  // The Title claims ~134 MB inside a record of a few bytes.
  Bytes row = record({nullValue(), {13 + 2 * ((1u << 27) - 1), {}}, blob({})});
  db.leaf(2, {{1, row}});
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  EXPECT_FALSE(c.next());
  EXPECT_FALSE(c.ok());
}

TEST(MiniSqliteTest, RefusesSchemaWithOversizedSql) {
  Db db(2);
  db.leaf(
      1,
      {{1, record({text("table"), text("Document"), text("Document"), intValue(2), {13 + 2 * ((1u << 27) - 1), {}}})}});
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::TableInfo info;
  EXPECT_FALSE(sql.findTable("Document", info));
}

TEST(MiniSqliteTest, StopsOnInteriorPageThatPointsAtItself) {
  Db db(2);
  db.schema(2);
  db.interior(2, {2}, 2);
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  bool ok = true;
  EXPECT_TRUE(scanTitles(sql, 2, &ok).empty());
  EXPECT_FALSE(ok);
}

TEST(MiniSqliteTest, StopsOnSharedSubtreesInsteadOfWalkingThemRepeatedly) {
  // Pages 2..21 are interior pages whose 8 cells all point at the next page: without a
  // visit limit the walk would read 8^20 pages.
  constexpr uint32_t depth = 20;
  Db db(depth + 2);
  db.schema(2);
  for (uint32_t p = 2; p < depth + 2; p++) db.interior(p, std::vector<uint32_t>(8, p + 1), p + 1);
  db.leaf(depth + 2, {{1, docRow("Leaf", {})}});
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  bool ok = true;
  const auto titles = scanTitles(sql, 2, &ok);
  EXPECT_FALSE(ok);
  EXPECT_LE(titles.size(), depth + 2);  // bounded by the page count
}

TEST(MiniSqliteTest, RefusesChildPagePastEndOfFile) {
  Db db(2);
  db.schema(2);
  db.interior(2, {}, 99);
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  bool ok = true;
  scanTitles(sql, 2, &ok);
  EXPECT_FALSE(ok);
}

TEST(MiniSqliteTest, RefusesCellPointerOutsideThePage) {
  Db db(3);
  db.schema(2);
  db.leaf(2, {{1, docRow("A", {})}});
  putU16(db.file, db.base(2) + 8, PAGE + 10);
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  bool ok = true;
  EXPECT_TRUE(scanTitles(sql, 2, &ok).empty());
  EXPECT_FALSE(ok);
}

TEST(MiniSqliteTest, RefusesCellCountLargerThanThePage) {
  Db db(2);
  db.schema(2);
  db.leaf(2, {{1, docRow("A", {})}});
  putU16(db.file, db.base(2) + 3, 0xffff);
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  bool ok = true;
  scanTitles(sql, 2, &ok);
  EXPECT_FALSE(ok);
}

TEST(MiniSqliteTest, RefusesOverflowPagePastEndOfFile) {
  Bytes content(1500, 0x5a);
  Db db(6);
  db.schema(2);
  db.leaf(2, {{1, docRow("Big", content)}}, 3);
  putU32(db.file, db.base(3), 1000);  // second overflow page is past the end
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  ASSERT_TRUE(c.next());
  size_t size = 0;
  EXPECT_FALSE(c.getColumnBytes(2, &size));
}

TEST(MiniSqliteTest, ColumnReaderStopsAtOverflowPagePastEndOfFile) {
  Bytes content(1500, 0x5a);
  Db db(6);
  db.schema(2);
  db.leaf(2, {{1, docRow("Big", content)}}, 3);
  putU32(db.file, db.base(3), 1000);  // second overflow page is past the end
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  ASSERT_TRUE(c.next());
  MiniSqlite::Cursor::ColumnReader reader;
  ASSERT_TRUE(c.openColumn(2, reader));
  Bytes out(content.size());
  EXPECT_EQ(reader.read(out.data(), out.size()), 0u);
  EXPECT_FALSE(reader.ok());
}

// Writes one leaf cell whose payload claims `claimed` bytes but holds only `local` on the page,
// followed by an overflow pointer. Used to fake records far larger than the file.
void oversizedCell(Db& db, uint32_t page, uint64_t claimed, const Bytes& local, uint32_t overflow) {
  Bytes cell = varint(claimed);
  cell.push_back(1);  // rowid
  cell.insert(cell.end(), local.begin(), local.end());
  cell.resize(cell.size() + 4);
  putU32(cell, cell.size() - 4, overflow);
  const size_t h = db.hdr(page);
  db.file[h] = 0x0d;
  putU16(db.file, h + 3, 1);
  const size_t at = db.base(page) + PAGE - cell.size();
  std::copy(cell.begin(), cell.end(), db.file.begin() + at);
  putU16(db.file, h + 8, static_cast<uint32_t>(at - db.base(page)));
  putU16(db.file, h + 5, static_cast<uint32_t>(at - db.base(page)));
}

uint32_t localBytes(uint64_t payload) {
  const uint32_t U = PAGE, X = U - 35, M = ((U - 12) * 32 / 255) - 23;
  const uint32_t K = M + static_cast<uint32_t>((payload - M) % (U - 4));
  return K <= X ? K : M;
}

TEST(MiniSqliteTest, RefusesPayloadLargerThanTheFile) {
  // A 200 MB record whose Title claims almost all of it, in a 3-page file.
  constexpr uint64_t claimed = 200000000;
  Bytes header = record({nullValue(), {13 + 2 * (claimed - 10), {}}, blob({})});
  header.resize(localBytes(claimed), 0);
  Db db(3);
  db.schema(2);
  oversizedCell(db, 2, claimed, header, 3);
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  EXPECT_FALSE(c.next());
  EXPECT_FALSE(c.ok());
}

TEST(MiniSqliteTest, RefusesTextOverTheTextLimit) {
  // 20 KB of text spread over overflow pages: a valid record, but larger than getText allows.
  const std::string title(20000, 'a');
  Db db(50);
  db.schema(2);
  db.leaf(2, {{1, record({nullValue(), text(title), blob({})})}}, 3);
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  ASSERT_TRUE(c.next());
  std::string out;
  EXPECT_FALSE(c.getText(1, out));
  size_t size = 0;
  EXPECT_TRUE(c.getColumnBytes(1, &size));
  EXPECT_EQ(size, title.size());
}

TEST(MiniSqliteTest, LoopingOverflowChainReadsNoMoreThanTheFile) {
  // The payload length is bounded by the file's pages, so even a chain that loops back on
  // itself is followed at most once per page.
  Bytes content(5000, 0x11);
  Db db(14);
  db.schema(2);
  db.leaf(2, {{1, docRow("Big", content)}}, 3);
  putU32(db.file, db.base(3), 3);  // first overflow page points at itself
  db.install();

  MiniSqlite sql;
  ASSERT_TRUE(sql.open(PATH));
  MiniSqlite::Cursor c = sql.scan(2);
  ASSERT_TRUE(c.next());
  const unsigned readsBefore = fake::reads;
  size_t size = 0;
  c.getColumnBytes(2, &size);
  EXPECT_LE(fake::reads - readsBefore, 2u * 14u);

  MiniSqlite::Cursor::ColumnReader reader;
  ASSERT_TRUE(c.openColumn(2, reader));
  Bytes out(content.size());
  const unsigned streamReadsBefore = fake::reads;
  reader.read(out.data(), out.size());
  EXPECT_LE(fake::reads - streamReadsBefore, 2u * 14u);
}

TEST(MiniSqliteTest, RefusesUsableSizeBelowSqliteMinimum) {
  Db db(2);
  db.file[20] = 255;  // reserved bytes leave 257 usable
  db.install();

  MiniSqlite sql;
  EXPECT_FALSE(sql.open(PATH));
}

TEST(MiniSqliteTest, RefusesTruncatedHeader) {
  Db db(1);
  db.file.resize(50);
  db.install();

  MiniSqlite sql;
  EXPECT_FALSE(sql.open(PATH));
}

}  // namespace
