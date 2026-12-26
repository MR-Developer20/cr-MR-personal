#include <BibleBooks.h>
#include <BuildScratch.h>
#include <HalStorage.h>
#include <Jwpub.h>
#include <JwpubHtmlSimplifier.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace {

constexpr const char* kCache = "/.crosspoint";
constexpr const char* kBook = "/jwpub/E/nwt_E.jwpub";

std::string readHostFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string scripture(const std::string& html, size_t piece = 3) {
  std::string out;
  JwpubHtmlSimplifier s(out, 4096, JwpubHtmlSimplifier::Mode::Scripture);
  for (size_t i = 0; i < html.size(); i += piece) {
    s.feed(reinterpret_cast<const uint8_t*>(html.data() + i), std::min(piece, html.size() - i));
  }
  return s.ok() ? out : "<overflow>";
}

class JwpubBibleTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fake::reset();
    fake::add(kCache, "");
    fake::files[kCache]->directory = true;
    fake::add(kBook, readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/bible.jwpub"));
    static uint8_t frameBuffer[48 * 1024];
    buildscratch::lend(frameBuffer, sizeof(frameBuffer));
  }
  void TearDown() override { buildscratch::reclaim(); }
};

}  // namespace

TEST(BibleBooksTest, NumbersChaptersThroughTheWholeBible) {
  EXPECT_EQ(bible::chapterIndex(1, 1), 0);
  EXPECT_EQ(bible::chapterIndex(2, 1), 50);
  EXPECT_EQ(bible::chapterIndex(bible::HEBREW_BOOK_COUNT + 1, 1), 929);
  EXPECT_EQ(bible::chapterIndex(66, 22), 1188);
  EXPECT_STREQ(bible::bookName(bible::Language::English, 66).name, "Revelation");
  EXPECT_STREQ(bible::bookName(bible::Language::Spanish, 1).name, "Génesis");
  for (uint8_t book = 1; book <= bible::BOOK_COUNT; ++book) {
    ASSERT_NE(bible::bookName(bible::Language::English, book).name, nullptr);
    ASSERT_NE(bible::bookName(bible::Language::Spanish, book).name, nullptr);
  }
}

TEST(JwpubScriptureTest, SeparatesRegionsFromOrdinarySpans) {
  EXPECT_EQ(scripture("<p><span class=\"v\">A<span class=\"m\">a<span class=\"tt m\"></span></span>B</span></p>"),
            "<p>AB</p>");
  EXPECT_EQ(scripture("<div class=\"groupFootnote\"><div class=\"fcc\"><p>x</p></div></div><div id=\"m\">y</div>"),
            "<div>y</div>");
  // Only the class attribute counts, whatever its position.
  EXPECT_EQ(scripture("<p><span data-class=\"fn\" title=\"class=\">keep</span></p>"), "<p>keep</p>");
  // Characters that share a first byte with the dropped marks survive.
  EXPECT_EQ(scripture("<p>\u00bfA\u00a0B? \u02bc \u02b9\u00b7</p>"), "<p>\u00bfA\u00a0B? \u02bc </p>");
}

TEST(JwpubScriptureTest, ArticlesKeepMarksAndClassedSpans) {
  std::string out;
  JwpubHtmlSimplifier s(out, 4096);
  const std::string html = "<p>A\u02b9b\u00b7c<span class=\"m\">a</span></p>";
  s.feed(reinterpret_cast<const uint8_t*>(html.data()), html.size());
  EXPECT_EQ(out, "<p>A\u02b9b\u00b7ca</p>");
}

TEST_F(JwpubBibleTest, ReadsAChapterWithoutNotesAndReferences) {
  Jwpub book(kBook, kCache);
  std::string html;
  ASSERT_TRUE(book.readBibleChapter(1, 1, html));
  EXPECT_EQ(html,
            "<header><h1><strong>GENESIS</strong></h1></header>"
            "<p><strong>1</strong> First verse about Abraham.</p>"
            "<p><sup>2 </sup>Second, with <em>style</em>.</p>");
}

TEST_F(JwpubBibleTest, FindsChaptersAcrossTheTable) {
  Jwpub book(kBook, kCache);
  std::string html;
  ASSERT_TRUE(book.readBibleChapter(35, 3, html));
  EXPECT_EQ(html, "<p>Song</p><p>Closing line</p>");
  ASSERT_TRUE(book.readBibleChapter(66, 22, html));
  EXPECT_EQ(html, "<p>Last chapter</p>");
  // Every row's book and chapter columns must agree with the lookup.
  for (uint8_t b = 1; b <= bible::BOOK_COUNT; ++b) {
    for (uint8_t c = 1; c <= bible::chapterCount(b); ++c) {
      ASSERT_TRUE(book.readBibleChapter(b, c, html)) << int(b) << ":" << int(c);
    }
  }
  EXPECT_FALSE(book.readBibleChapter(0, 1, html));
  EXPECT_FALSE(book.readBibleChapter(67, 1, html));
  EXPECT_FALSE(book.readBibleChapter(31, 2, html));
}

TEST_F(JwpubBibleTest, ExtractsAgainWhenTheFileIsReplaced) {
  Jwpub book(kBook, kCache);
  std::string html;
  EXPECT_FALSE(book.isBibleReady());
  ASSERT_TRUE(book.readBibleChapter(66, 22, html));
  EXPECT_TRUE(book.isBibleReady());

  // An interrupted extraction leaves no stamp.
  Storage.remove((book.getCachePath() + "/bible.db.src").c_str());
  EXPECT_FALSE(book.isBibleReady());
  ASSERT_TRUE(book.readBibleChapter(66, 22, html));
  EXPECT_TRUE(book.isBibleReady());

  // A publication without chapters replaces the Bible: the old text must not be served.
  fake::add(kBook, readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/dated.jwpub"));
  EXPECT_FALSE(book.isBibleReady());
  EXPECT_FALSE(book.readBibleChapter(66, 22, html));
}

TEST_F(JwpubBibleTest, RefusesAChapterWhenTheHeapIsLow) {
  Jwpub book(kBook, kCache);
  std::string html;
  fake::freeHeap = 30 * 1024;
  EXPECT_FALSE(book.readBibleChapter(1, 1, html));
  fake::freeHeap = 128 * 1024;
  EXPECT_TRUE(book.readBibleChapter(1, 1, html));
}

TEST(JwpubBibleNameTest, RecognisesBibleNames) {
  EXPECT_TRUE(Jwpub::isBibleName("nwt_E.jwpub"));
  EXPECT_TRUE(Jwpub::isBibleName("NWT_S.jwpub"));
  EXPECT_FALSE(Jwpub::isBibleName("nwtsty_E.jwpub"));
  EXPECT_FALSE(Jwpub::isBibleName("nwt_E.epub"));
  EXPECT_FALSE(Jwpub::isBibleName("es27_E.jwpub"));
}

// Local check against the real publications, which cannot be committed:
// JWPUB_BIBLE_FILE=/path/nwt_E.jwpub ./JwpubTest --gtest_filter='*RealBible*'
// JWPUB_BIBLE_DUMP=/dir also writes each chapter's HTML there.
TEST_F(JwpubBibleTest, RealBible) {
  const char* file = std::getenv("JWPUB_BIBLE_FILE");
  if (!file) GTEST_SKIP() << "JWPUB_BIBLE_FILE not set";
  const char* dump = std::getenv("JWPUB_BIBLE_DUMP");
  fake::add(kBook, readHostFile(file));
  Jwpub book(kBook, kCache);
  std::string html;
  size_t largest = 0;
  for (uint8_t b = 1; b <= bible::BOOK_COUNT; ++b) {
    for (uint8_t c = 1; c <= bible::chapterCount(b); ++c) {
      ASSERT_TRUE(book.readBibleChapter(b, c, html)) << int(b) << ":" << int(c);
      largest = std::max(largest, html.size());
      if (dump) {
        std::ofstream(std::string(dump) + "/" + std::to_string(b) + "_" + std::to_string(c) + ".html") << html;
      }
    }
  }
  std::printf("largest chapter: %zu bytes\n", largest);
}
