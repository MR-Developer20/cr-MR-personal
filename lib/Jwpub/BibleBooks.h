#pragma once

#include <cstdint>

// The Bible's books and chapter counts. Fixed data kept in flash, so the book and chapter
// grids need no file access.
namespace bible {

inline constexpr uint8_t BOOK_COUNT = 66;
// Books 1-39 are the Hebrew-Aramaic Scriptures, the rest the Christian Greek Scriptures.
inline constexpr uint8_t HEBREW_BOOK_COUNT = 39;

struct BookName {
  const char* shortName;  // fits a grid cell
  const char* name;
};

// Also the language of the other Today texts. The values are saved in state.json: only append.
enum class Language : uint8_t { English, Spanish };

// `book` is 1-66 throughout.
const BookName& bookName(Language language, uint8_t book);
// Heading of the part that holds `book`.
const char* partName(Language language, uint8_t book);
uint8_t chapterCount(uint8_t book);
// Position of a chapter in the whole Bible, from 0.
uint16_t chapterIndex(uint8_t book, uint8_t chapter);

}  // namespace bible
