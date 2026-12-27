#include <BuildScratch.h>
#include <HalStorage.h>
#include <Jwpub.h>
#include <JwpubHtmlSimplifier.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace {

constexpr const char* kCache = "/.crosspoint";
constexpr const char* kBook = "/books/tst27_E.jwpub";

std::string readHostFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string simplify(const std::string& html, size_t cap = 4096, size_t piece = 3) {
  std::string out;
  JwpubHtmlSimplifier s(out, cap);
  // Small pieces so tags and quoted attributes straddle feed() calls.
  for (size_t i = 0; i < html.size(); i += piece) {
    const size_t n = std::min(piece, html.size() - i);
    s.feed(reinterpret_cast<const uint8_t*>(html.data() + i), n);
  }
  return s.ok() ? out : "<overflow>";
}

class JwpubDatedTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fake::reset();
    fake::add(kCache, "");
    fake::files[kCache]->directory = true;
    fake::add(kBook, readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/dated.jwpub"));
    static uint8_t frameBuffer[48 * 1024];
    buildscratch::lend(frameBuffer, sizeof(frameBuffer));
  }
  void TearDown() override { buildscratch::reclaim(); }
};

}  // namespace

TEST(JwpubHtmlSimplifierTest, KeepsStructureDropsAttributesAndMedia) {
  EXPECT_EQ(simplify("<h1 class=\"a\" id=\"p1\"><strong>JAN 4</strong></h1><p data-x='1>2'>A &amp; B<br>C</p>"),
            "<h1><strong>JAN 4</strong></h1><p>A &amp; B<br/>C</p>");
  EXPECT_EQ(simplify("<div><figure><img src=\"x\" alt=\"a > b\"/><figcaption>cap</figcaption></figure>after</div>"),
            "<div>after</div>");
  EXPECT_EQ(simplify("<li><p>Q?</p><label for=\"t\">Your answer</label><textarea id=\"t\"></textarea></li>"),
            "<li><p>Q?</p></li>");
  EXPECT_EQ(simplify("<p><a href=\"jwpub://b/1\">Eze 12:1</a><span class=\"pageNum\"></span></p>"), "<p>Eze 12:1</p>");
  EXPECT_EQ(simplify("<!-- it's a note --><p>x</p>"), "<p>x</p>");
  EXPECT_EQ(simplify("<?xml version=\"1.0\"?><p>y</p>"), "<p>y</p>");
}

TEST(JwpubHtmlSimplifierTest, StopsAtTheSizeCap) {
  EXPECT_EQ(simplify("<p>0123456789</p>", 10), "<overflow>");
  EXPECT_EQ(simplify("<p>01234</p>", 12), "<p>01234</p>");
}

TEST_F(JwpubDatedTest, FindsTheEntryCoveringTheDate) {
  Jwpub book(kBook, kCache);
  Jwpub::DatedEntry entry;
  ASSERT_EQ(book.findDatedEntry(20270113, entry), Jwpub::DatedResult::Covering);
  EXPECT_EQ(entry.firstDate, 20270111u);
  EXPECT_EQ(entry.lastDate, 20270117u);
  EXPECT_EQ(entry.html,
            "<header><h1><strong>JANUARY 11-17</strong></h1></header>"
            "<div><p>Song 1 &amp; Prayer<br/>(1&#160;min.)</p><div></div>"
            "<ul><li><p>Question?</p></li></ul><p>Eze 12:1 <em>w22.11</em></p></div>");

  // Both ends of a range are inclusive.
  ASSERT_EQ(book.findDatedEntry(20270104, entry), Jwpub::DatedResult::Covering);
  EXPECT_EQ(entry.html, "<p>Week one</p>");
  ASSERT_EQ(book.findDatedEntry(20270110, entry), Jwpub::DatedResult::Covering);
  EXPECT_EQ(entry.firstDate, 20270104u);
}

TEST_F(JwpubDatedTest, FallsBackToTheNextEntryInAGap) {
  Jwpub book(kBook, kCache);
  Jwpub::DatedEntry entry;
  // Before the publication starts: the earliest entry, although it is stored second.
  ASSERT_EQ(book.findDatedEntry(20261213, entry), Jwpub::DatedResult::Upcoming);
  EXPECT_EQ(entry.firstDate, 20270104u);
  EXPECT_EQ(entry.html, "<p>Week one</p>");
  // Between entries.
  ASSERT_EQ(book.findDatedEntry(20270120, entry), Jwpub::DatedResult::Upcoming);
  EXPECT_EQ(entry.firstDate, 20270201u);
  // After the last entry.
  EXPECT_EQ(book.findDatedEntry(20270301, entry), Jwpub::DatedResult::None);
}

TEST_F(JwpubDatedTest, KeepsTheExtractedDatabaseForLaterLookups) {
  Jwpub book(kBook, kCache);
  Jwpub::DatedEntry entry;
  ASSERT_EQ(book.findDatedEntry(20270104, entry), Jwpub::DatedResult::Covering);
  const std::string db = book.getCachePath() + "/dated.db";
  EXPECT_TRUE(Storage.exists(db.c_str()));
  EXPECT_FALSE(Storage.exists((db + ".part").c_str()));
  EXPECT_FALSE(Storage.exists((book.getCachePath() + "/contents.zip").c_str()));
}

TEST_F(JwpubDatedTest, ReadsACompressedContentsArchive) {
  fake::add(kBook, readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/dated_packed.jwpub"));
  Jwpub book(kBook, kCache);
  Jwpub::DatedEntry entry;
  ASSERT_EQ(book.findDatedEntry(20270104, entry), Jwpub::DatedResult::Covering);
  EXPECT_EQ(entry.html, "<p>Week one</p>");
  EXPECT_FALSE(Storage.exists((book.getCachePath() + "/contents.zip").c_str()));
}

TEST_F(JwpubDatedTest, AStudyEditionsWeekOpensItsArticle) {
  fake::add("/books/w_E_202610.jwpub", readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/study.jwpub"));
  Jwpub book("/books/w_E_202610.jwpub", kCache);
  Jwpub::DatedEntry entry;
  ASSERT_EQ(book.findDatedEntry(20261210, entry), Jwpub::DatedResult::Covering);
  EXPECT_EQ(entry.html,
            "<header><h1><strong>A made-up article</strong></h1></header>"
            "<div><p>1. Why?</p><p>1 Because.</p></div>");
}

TEST_F(JwpubDatedTest, AStudyWeekWithoutItsArticleIsAnError) {
  fake::add("/books/w_E_202610.jwpub", readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/study.jwpub"));
  Jwpub book("/books/w_E_202610.jwpub", kCache);
  Jwpub::DatedEntry entry;
  EXPECT_EQ(book.findDatedEntry(20261215, entry), Jwpub::DatedResult::Error);
  EXPECT_TRUE(entry.html.empty());
}

TEST_F(JwpubDatedTest, PublicationWithoutDatedTextHasNoEntries) {
  fake::add("/books/plain.jwpub", readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/synthetic.jwpub"));
  Jwpub book("/books/plain.jwpub", kCache);
  Jwpub::DatedEntry entry;
  EXPECT_EQ(book.findDatedEntry(20270104, entry), Jwpub::DatedResult::None);
}

// Local check against real publications, which cannot be committed:
// JWPUB_REAL_DIR=/path/with/jwpubs JWPUB_REAL_DATE=20270105 ./JwpubTest --gtest_filter='*RealFiles*'
TEST_F(JwpubDatedTest, RealFiles) {
  const char* dir = std::getenv("JWPUB_REAL_DIR");
  if (!dir) GTEST_SKIP() << "JWPUB_REAL_DIR not set";
  const char* dateText = std::getenv("JWPUB_REAL_DATE");
  const uint32_t date = dateText ? static_cast<uint32_t>(std::strtoul(dateText, nullptr, 10)) : 20270105;
  for (const auto& file : std::filesystem::directory_iterator(dir)) {
    if (file.path().extension() != ".jwpub") continue;
    const std::string path = "/books/" + file.path().filename().string();
    fake::add(path, readHostFile(file.path()));
    Jwpub book(path, kCache);
    Jwpub::DatedEntry entry;
    const auto result = book.findDatedEntry(date, entry);
    std::printf("%s: result=%d %u-%u, %zu bytes\n%s\n\n", path.c_str(), static_cast<int>(result), entry.firstDate,
                entry.lastDate, entry.html.size(), entry.html.c_str());
    EXPECT_EQ(result, Jwpub::DatedResult::Covering);
  }
}

TEST(JwpubDatedKindTest, RecognisesDailyTextAndWorkbookNames) {
  using Kind = Jwpub::DatedKind;
  EXPECT_EQ(Jwpub::datedKindOf("es27_E.jwpub"), Kind::DailyText);
  EXPECT_EQ(Jwpub::datedKindOf("ES28_S.jwpub"), Kind::DailyText);
  EXPECT_EQ(Jwpub::datedKindOf("mwb_E_202701.jwpub"), Kind::MeetingWorkbook);
  EXPECT_EQ(Jwpub::datedKindOf("esv.jwpub"), Kind::None);
  EXPECT_EQ(Jwpub::datedKindOf("es27_E.epub"), Kind::None);
  EXPECT_EQ(Jwpub::datedKindOf("w_E_202701.jwpub"), Kind::Watchtower);
  EXPECT_EQ(Jwpub::datedKindOf("wp_E_202701.jwpub"), Kind::None);
}

TEST(JwpubDatedKindTest, ReadsTheStartDateFromTheName) {
  EXPECT_EQ(Jwpub::datedNameStart("es27_E.jwpub"), 20270101u);
  EXPECT_EQ(Jwpub::datedNameStart("w_E_202610.jwpub"), 20261201u);
  EXPECT_EQ(Jwpub::datedNameStart("w_S_202611.jwpub"), 20270101u);
  EXPECT_EQ(Jwpub::datedNameStart("w_E_202612.jwpub"), 20270201u);
  EXPECT_EQ(Jwpub::datedNameStart("mwb_E_202611.jwpub"), 20261101u);
  EXPECT_EQ(Jwpub::datedNameStart("mwb_E_202613.jwpub"), 0u);
  EXPECT_EQ(Jwpub::datedNameStart("mwb.jwpub"), 0u);
  EXPECT_EQ(Jwpub::datedNameStart("notes.jwpub"), 0u);
}
