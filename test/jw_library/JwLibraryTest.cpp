#include <JwCatalog.h>
#include <JwTransfer.h>
#include <JwpubHtmlSplit.h>
#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

using jwlib::Publication;
using jwlib::Slot;

namespace {

std::string fileFor(const Slot slot, const uint32_t date, const char language = 'E') {
  Publication p;
  return jwlib::publicationFor(slot, date, language, p) ? p.fileName : "";
}

std::vector<uint8_t> frame(const uint32_t offset, const std::string& bytes) {
  std::vector<uint8_t> out;
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(offset >> (8 * i)));
  out.insert(out.end(), bytes.begin(), bytes.end());
  return out;
}

}  // namespace

TEST(JwCatalogTest, ListsTheSixPublicationsOfADay) {
  EXPECT_EQ(fileFor(Slot::DailyCurrent, 20261227), "es26_E.jwpub");
  EXPECT_EQ(fileFor(Slot::DailyNext, 20261227), "es27_E.jwpub");
  EXPECT_EQ(fileFor(Slot::MidweekCurrent, 20261227), "mwb_E_202611.jwpub");
  EXPECT_EQ(fileFor(Slot::MidweekNext, 20261227), "mwb_E_202701.jwpub");
  EXPECT_EQ(fileFor(Slot::WeekendCurrent, 20261227), "w_E_202610.jwpub");
  EXPECT_EQ(fileFor(Slot::WeekendNext, 20261227, 'S'), "w_S_202611.jwpub");
}

TEST(JwCatalogTest, CutsMeetingIssuesAtWeeks) {
  // Friday January 1 2027 is in the week of Monday December 28.
  EXPECT_EQ(fileFor(Slot::MidweekCurrent, 20270101), "mwb_E_202611.jwpub");
  EXPECT_EQ(fileFor(Slot::WeekendCurrent, 20270103), "w_E_202610.jwpub");
  EXPECT_EQ(fileFor(Slot::MidweekCurrent, 20270104), "mwb_E_202701.jwpub");
  EXPECT_EQ(fileFor(Slot::WeekendCurrent, 20270104), "w_E_202611.jwpub");
  // The daily text follows the calendar.
  EXPECT_EQ(fileFor(Slot::DailyCurrent, 20270101), "es27_E.jwpub");
}

TEST(JwCatalogTest, CrossesYearsAndRefusesNonDates) {
  EXPECT_EQ(fileFor(Slot::WeekendCurrent, 20270215), "w_E_202612.jwpub");
  EXPECT_EQ(fileFor(Slot::WeekendNext, 20270215), "w_E_202701.jwpub");
  Publication p;
  EXPECT_FALSE(jwlib::publicationFor(Slot::DailyCurrent, 0, 'E', p));
  EXPECT_FALSE(jwlib::publicationFor(Slot::DailyCurrent, 20261300, 'E', p));
}

TEST(JwCatalogTest, BuildsTheLinkRequest) {
  Publication p;
  ASSERT_TRUE(jwlib::publicationFor(Slot::DailyNext, 20261227, 'S', p));
  EXPECT_EQ(jwlib::mediaLinkUrl(p, 'S'),
            "https://b.jw-cdn.org/apis/pub-media/GETPUBMEDIALINKS?output=json&pub=es27&issue=&fileformat=JWPUB"
            "&alllangs=0&langwritten=S");
}

TEST(JwCatalogTest, ReadsTheLinkAnswer) {
  const std::string json =
      R"({"pubName":"x","files":{"E":{"JWPUB":[{"title":"Regular","file":{"url":"https://example.org/w.jwpub",)"
      R"("checksum":"0123456789abcdef0123456789abcdef"},"filesize":5609093,"track":0}]}}})";
  jwlib::MediaLink link;
  ASSERT_TRUE(jwlib::parseMediaLink(json.data(), json.size(), 'E', link));
  EXPECT_EQ(link.url, "https://example.org/w.jwpub");
  EXPECT_EQ(link.size, 5609093u);
  EXPECT_STREQ(link.md5, "0123456789abcdef0123456789abcdef");
  EXPECT_FALSE(jwlib::parseMediaLink(json.data(), json.size(), 'S', link));
  EXPECT_FALSE(jwlib::parseMediaLink(json.data(), 40, 'E', link));
  const std::string plain = R"({"files":{"E":{"JWPUB":[{"file":{"url":"http://a/b",)"
                            R"("checksum":"0123456789abcdef0123456789abcdef"},"filesize":1}]}}})";
  EXPECT_FALSE(jwlib::parseMediaLink(plain.data(), plain.size(), 'E', link));
}

TEST(JwTransferTest, EncodesRequests) {
  uint8_t out[jwlib::MAX_REQUEST_BYTES];
  ASSERT_EQ(jwlib::encodeRequest(jwlib::Op::ReadManifest, 0x01020304, 4096, "", out), 9u);
  const uint8_t manifest[] = {1, 4, 3, 2, 1, 0, 16, 0, 0};
  EXPECT_EQ(memcmp(out, manifest, sizeof(manifest)), 0);
  ASSERT_EQ(jwlib::encodeRequest(jwlib::Op::Received, 9, 9, "es27_E.jwpub", out), 13u);
  EXPECT_EQ(out[0], 3);
  EXPECT_EQ(std::string(reinterpret_cast<char*>(out + 1), 12), "es27_E.jwpub");
}

TEST(JwTransferTest, AcceptsOnlyPublicationNames) {
  char language = 0;
  EXPECT_TRUE(jwlib::isValidFileName("mwb_S_202701.jwpub", &language));
  EXPECT_EQ(language, 'S');
  EXPECT_TRUE(jwlib::isValidFileName("nwt_E.jwpub"));
  EXPECT_FALSE(jwlib::isValidFileName("../es27_E.jwpub"));
  EXPECT_FALSE(jwlib::isValidFileName("a/b_E.jwpub"));
  EXPECT_FALSE(jwlib::isValidFileName("es27_F.jwpub"));
  EXPECT_FALSE(jwlib::isValidFileName("es27.jwpub"));
  EXPECT_FALSE(jwlib::isValidFileName("es27_E.epub"));
  EXPECT_FALSE(jwlib::isValidFileName("._E.jwpub"));
  EXPECT_FALSE(jwlib::isValidFileName(std::string(40, 'a') + "_E.jwpub"));
}

TEST(JwTransferTest, ReadsAManifest) {
  jwlib::ManifestFile files[2];
  size_t count = 0;
  ASSERT_TRUE(jwlib::parseManifest(
      "CPLIB 1\n10\tdeadBEEF\tes27_E.jwpub\n5\t1\t../x_E.jwpub\n7\tff\tw_S_202610.jwpub\n8\t1\tes26_E.jwpub\nEND\n",
      files, 2, count));
  ASSERT_EQ(count, 2u);
  EXPECT_EQ(files[0].size, 10u);
  EXPECT_EQ(files[0].crc, 0xdeadbeefu);
  EXPECT_STREQ(files[1].name, "w_S_202610.jwpub");
  EXPECT_EQ(files[1].language, 'S');
  EXPECT_FALSE(jwlib::parseManifest("CPLIB 2\nEND\n", files, 2, count));
  EXPECT_FALSE(jwlib::parseManifest("CPLIB 1\n10\tff\tes27_E.jwpub\n", files, 2, count));
  EXPECT_FALSE(jwlib::parseManifest("CPLIB 1\n4294967296\tff\tes27_E.jwpub\nEND\n", files, 2, count));
}

TEST(JwTransferTest, MatchesZlibCrc) {
  const char* text = "123456789";
  const auto* bytes = reinterpret_cast<const uint8_t*>(text);
  EXPECT_EQ(jwlib::crc32(0, bytes, 9), 0xcbf43926u);
  EXPECT_EQ(jwlib::crc32(jwlib::crc32(0, bytes, 4), bytes + 4, 5), 0xcbf43926u);
}

TEST(JwTransferTest, AssemblesAWindowFromFrames) {
  uint8_t buffer[8];
  jwlib::Window window;
  window.begin(100, 8, buffer);
  const auto a = frame(100, "abcde");
  window.feed(a.data(), a.size());
  EXPECT_FALSE(window.complete());
  const auto b = frame(105, "fgh");
  window.feed(b.data(), b.size());
  EXPECT_TRUE(window.complete());
  EXPECT_EQ(std::string(reinterpret_cast<char*>(buffer), 8), "abcdefgh");
}

TEST(JwTransferTest, EndsAtAnEmptyFrameAndBreaksOnGapsAndOverruns) {
  uint8_t buffer[4];
  jwlib::Window window;
  window.begin(0, 4, buffer);
  const auto end = frame(0, "");
  window.feed(end.data(), end.size());
  EXPECT_TRUE(window.complete());
  EXPECT_EQ(window.received(), 0u);

  // Left over from the request before: ignored until this one's first byte arrives.
  window.begin(0, 4, buffer);
  const auto stale = frame(2, "c");
  window.feed(stale.data(), stale.size());
  EXPECT_FALSE(window.broken());
  const auto start = frame(0, "a");
  window.feed(start.data(), start.size());
  window.feed(stale.data(), stale.size());
  EXPECT_TRUE(window.broken());

  // A short answer, the manifest's, ends with an empty frame.
  window.begin(0, 4, buffer);
  const auto text = frame(0, "ab");
  window.feed(text.data(), text.size());
  EXPECT_FALSE(window.complete());
  const auto after = frame(2, "");
  window.feed(after.data(), after.size());
  EXPECT_TRUE(window.complete());
  EXPECT_EQ(window.received(), 2u);

  window.begin(0, 4, buffer);
  const auto long5 = frame(0, "abcde");
  window.feed(long5.data(), long5.size());
  EXPECT_TRUE(window.broken());
}

TEST(HtmlSplitTest, LeavesShortTextWhole) {
  std::string out;
  EXPECT_EQ(jwpub::htmlPart("<p>one</p><p>two</p>", 100, 0, out), 1);
  EXPECT_EQ(out, "<p>one</p><p>two</p>");
}

TEST(HtmlSplitTest, ClosesAndReopensWrappers) {
  const std::string html = "<header><h1>T</h1></header><div><p>aaaaaaaaaa</p><p>bbbbbbbbbb</p><p>cccccccccc</p></div>";
  std::string first;
  std::string second;
  const int parts = jwpub::htmlPart(html, 60, 0, first);
  ASSERT_EQ(parts, 2);
  EXPECT_EQ(first, "<header><h1>T</h1></header><div><p>aaaaaaaaaa</p></div>");
  EXPECT_EQ(jwpub::htmlPart(html, 60, 1, second), 2);
  EXPECT_EQ(second, "<div><p>bbbbbbbbbb</p><p>cccccccccc</p></div>");
}

TEST(HtmlSplitTest, PrefersASubheadingAndNeverCutsAList) {
  const std::string html = "<p>aaaaaaaaaaaa</p><h2>Next</h2><p>b</p><p>cccccccccccccccccccc</p>";
  std::string out;
  jwpub::htmlPart(html, 38, 0, out);
  EXPECT_EQ(out, "<p>aaaaaaaaaaaa</p>");
  const std::string list = "<p>x</p><ul><li><p>aaaaaaaaaa</p></li><li><p>bbbbbbbbbb</p></li></ul><p>y</p>";
  ASSERT_EQ(jwpub::htmlPart(list, 30, 1, out), 3);
  EXPECT_EQ(out, "<ul><li><p>aaaaaaaaaa</p></li><li><p>bbbbbbbbbb</p></li></ul>");
}
