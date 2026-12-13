#include <BuildScratch.h>
#include <HalStorage.h>
#include <Jwpub.h>
#include <JwpubCrypto.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <sstream>
#include <string>

// The replacement operators below pair malloc with free, which GCC cannot see through.
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"

// Largest single operator-new request, to show that no document is buffered whole.
namespace {
size_t largestAllocation = 0;
}  // namespace

void* operator new(size_t size) {
  largestAllocation = std::max(largestAllocation, size);
  if (void* p = std::malloc(size ? size : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](size_t size) { return operator new(size); }
void* operator new(size_t size, const std::nothrow_t&) noexcept {
  largestAllocation = std::max(largestAllocation, size);
  return std::malloc(size ? size : 1);
}
void* operator new[](size_t size, const std::nothrow_t& tag) noexcept { return operator new(size, tag); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }

namespace {

constexpr const char* kNotice = "[unreadable]";  // matches NOTICE in make_fixture.py
constexpr const char* kCache = "/.crosspoint";

std::string readHostFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string readFakeFile(const std::string& path) {
  const auto it = fake::files.find(path);
  return it == fake::files.end() ? std::string() : std::string(it->second->bytes.begin(), it->second->bytes.end());
}

class JwpubTest : public ::testing::Test {
 protected:
  void SetUp() override {
    fake::reset();
    fake::add(kCache, "");
    fake::files[kCache]->directory = true;
  }
};

TEST_F(JwpubTest, ConvertsSyntheticPublicationToText) {
  const std::string fixture = JWPUB_FIXTURE_DIR;
  fake::add("/books/tst27_E.jwpub", readHostFile(fixture + "/synthetic.jwpub"));

  Jwpub book("/books/tst27_E.jwpub", kCache);
  // As on the device, the reader lends the framebuffer, so inflate's fixed 32 KB window
  // comes from there and the heap only sees what scales with the book.
  static uint8_t frameBuffer[48 * 1024];
  buildscratch::lend(frameBuffer, sizeof(frameBuffer));
  largestAllocation = 0;
  const bool loaded = book.load(kNotice);
  const size_t largest = largestAllocation;
  buildscratch::reclaim();
  ASSERT_TRUE(loaded);
  EXPECT_EQ(book.getTitle(), "Synthetic Test Publication");
  EXPECT_EQ(readFakeFile(book.getContentPath()), readHostFile(fixture + "/synthetic.expected.txt"));
  // The long chapter's ciphertext is 15 KB; streaming keeps every buffer well below that.
  EXPECT_LT(largest, 12u * 1024u);

  // Staging files are gone; only the text remains.
  EXPECT_FALSE(Storage.exists((book.getCachePath() + "/pub.db").c_str()));
  EXPECT_FALSE(Storage.exists((book.getCachePath() + "/contents.zip").c_str()));
  EXPECT_FALSE(Storage.exists((book.getContentPath() + ".part").c_str()));
}

TEST_F(JwpubTest, ReusesCachedTextWithoutConvertingAgain) {
  fake::add("/books/tst27_E.jwpub", readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/synthetic.jwpub"));
  {
    Jwpub first("/books/tst27_E.jwpub", kCache);
    ASSERT_TRUE(first.load(kNotice));
  }
  Jwpub second("/books/tst27_E.jwpub", kCache);
  fake::add(second.getContentPath(), "cached");
  ASSERT_TRUE(second.load(kNotice));
  EXPECT_EQ(readFakeFile(second.getContentPath()), "cached");
}

TEST_F(JwpubTest, SdReadErrorMidChapterCachesNothing) {
  fake::add("/books/tst27_E.jwpub", readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/synthetic.jwpub"));
  // Pages 10-16 of the 1 KB-page database are the long chapter's overflow chain. A read
  // error there may be temporary, so the book must not be cached with a notice instead.
  fake::failBegin = 9 * 1024;
  fake::failEnd = 16 * 1024;
  Storage.failNextDb = true;
  Jwpub book("/books/tst27_E.jwpub", kCache);
  EXPECT_FALSE(book.load(kNotice));
  Storage.failNextDb = false;
  EXPECT_FALSE(Storage.exists(book.getContentPath().c_str()));
  EXPECT_FALSE(Storage.exists((book.getContentPath() + ".part").c_str()));
}

TEST_F(JwpubTest, ReplacesTextCachedByOlderFirmware) {
  fake::add("/books/tst27_E.jwpub", readHostFile(std::string(JWPUB_FIXTURE_DIR) + "/synthetic.jwpub"));
  Jwpub book("/books/tst27_E.jwpub", kCache);
  book.setupCacheDir();
  const std::string legacy = book.getCachePath() + "/content.txt";
  fake::add(legacy, "old text without the long chapter");
  ASSERT_TRUE(book.load(kNotice));
  EXPECT_FALSE(Storage.exists(legacy.c_str()));
  EXPECT_NE(readFakeFile(book.getContentPath()).find("Long chapter"), std::string::npos);
}

TEST_F(JwpubTest, FailsWithoutManifest) {
  fake::add("/books/empty.jwpub", "PK\x05\x06" + std::string(18, '\0'));
  Jwpub book("/books/empty.jwpub", kCache);
  EXPECT_FALSE(book.load(kNotice));
  EXPECT_FALSE(Storage.exists(book.getContentPath().c_str()));
}

TEST(JwpubCryptoTest, PieceDecryptMatchesOneShot) {
  uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE];
  ASSERT_TRUE(JwpubCrypto::deriveKeyIv(0, "tst27", 2027, 20270100, keyIv));
  // Any 64 bytes ending in valid padding after decryption is hard to craft by hand, so
  // decrypt the same random ciphertext both ways and compare the raw blocks instead.
  uint8_t whole[64];
  for (size_t i = 0; i < sizeof(whole); i++) whole[i] = static_cast<uint8_t>(i * 13 + 5);
  uint8_t pieces[64];
  std::copy(std::begin(whole), std::end(whole), pieces);

  JwpubCrypto::CbcDecryptor one;
  ASSERT_TRUE(one.begin(keyIv));
  size_t n = 0;
  ASSERT_TRUE(one.update(whole, sizeof(whole), /*last=*/false, &n));
  JwpubCrypto::CbcDecryptor split;
  ASSERT_TRUE(split.begin(keyIv));
  ASSERT_TRUE(split.update(pieces, 16, false, &n));
  ASSERT_TRUE(split.update(pieces + 16, 48, false, &n));
  EXPECT_TRUE(std::equal(std::begin(whole), std::end(whole), pieces));
}

TEST(JwpubCryptoTest, RefusesPartialBlocks) {
  uint8_t keyIv[JwpubCrypto::KEY_IV_SIZE] = {};
  JwpubCrypto::CbcDecryptor dec;
  ASSERT_TRUE(dec.begin(keyIv));
  uint8_t data[20] = {};
  size_t n = 0;
  EXPECT_FALSE(dec.update(data, sizeof(data), false, &n));
  EXPECT_FALSE(dec.update(data, 0, true, &n));
}

// Real publications are copyrighted, so they stay out of the repository. Point
// JWPUB_SAMPLE_DIR at a folder of .jwpub files to check that every document decodes.
TEST_F(JwpubTest, ConvertsRealSamplesWhenProvided) {
  const char* dir = std::getenv("JWPUB_SAMPLE_DIR");
  if (!dir) GTEST_SKIP() << "set JWPUB_SAMPLE_DIR to a folder of .jwpub files";
  int checked = 0;
  for (const auto& entry : std::filesystem::directory_iterator(dir)) {
    if (entry.path().extension() != ".jwpub") continue;
    SetUp();
    const std::string path = "/books/" + entry.path().filename().string();
    fake::add(path, readHostFile(entry.path()));
    Jwpub book(path, kCache);
    ASSERT_TRUE(book.load(kNotice)) << entry.path();
    const std::string text = readFakeFile(book.getContentPath());
    EXPECT_GT(text.size(), 100u) << entry.path();
    EXPECT_EQ(text.find(kNotice), std::string::npos) << entry.path();
    if (const char* out = std::getenv("JWPUB_SAMPLE_OUT")) {
      std::ofstream(std::filesystem::path(out) / (entry.path().stem().string() + ".txt"), std::ios::binary) << text;
    }
    checked++;
  }
  EXPECT_GT(checked, 0);
}

}  // namespace
