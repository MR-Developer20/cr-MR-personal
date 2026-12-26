#include "BibleBooks.h"

namespace bible {
namespace {

constexpr uint8_t CHAPTERS[BOOK_COUNT] = {50, 40,  27, 36, 34, 24, 21, 4,  31, 24, 22, 25, 29, 36, 10, 13, 10,
                                          42, 150, 31, 12, 8,  66, 52, 5,  48, 12, 14, 3,  9,  1,  4,  7,  3,
                                          3,  3,   2,  14, 4,  28, 16, 24, 21, 28, 16, 16, 13, 6,  6,  4,  4,
                                          5,  3,   6,  4,  3,  1,  13, 5,  5,  3,  5,  1,  1,  1,  22};

constexpr BookName ENGLISH[BOOK_COUNT] = {
    {"Ge", "Genesis"},
    {"Ex", "Exodus"},
    {"Le", "Leviticus"},
    {"Nu", "Numbers"},
    {"De", "Deuteronomy"},
    {"Jos", "Joshua"},
    {"Jg", "Judges"},
    {"Ru", "Ruth"},
    {"1Sa", "1 Samuel"},
    {"2Sa", "2 Samuel"},
    {"1Ki", "1 Kings"},
    {"2Ki", "2 Kings"},
    {"1Ch", "1 Chronicles"},
    {"2Ch", "2 Chronicles"},
    {"Ezr", "Ezra"},
    {"Ne", "Nehemiah"},
    {"Es", "Esther"},
    {"Job", "Job"},
    {"Ps", "Psalms"},
    {"Pr", "Proverbs"},
    {"Ec", "Ecclesiastes"},
    {"Ca", "Song of Solomon"},
    {"Isa", "Isaiah"},
    {"Jer", "Jeremiah"},
    {"La", "Lamentations"},
    {"Eze", "Ezekiel"},
    {"Da", "Daniel"},
    {"Ho", "Hosea"},
    {"Joe", "Joel"},
    {"Am", "Amos"},
    {"Ob", "Obadiah"},
    {"Jon", "Jonah"},
    {"Mic", "Micah"},
    {"Na", "Nahum"},
    {"Hab", "Habakkuk"},
    {"Zep", "Zephaniah"},
    {"Hag", "Haggai"},
    {"Zec", "Zechariah"},
    {"Mal", "Malachi"},
    {"Mt", "Matthew"},
    {"Mr", "Mark"},
    {"Lu", "Luke"},
    {"Joh", "John"},
    {"Ac", "Acts"},
    {"Ro", "Romans"},
    {"1Co", "1 Corinthians"},
    {"2Co", "2 Corinthians"},
    {"Ga", "Galatians"},
    {"Eph", "Ephesians"},
    {"Php", "Philippians"},
    {"Col", "Colossians"},
    {"1Th", "1 Thessalonians"},
    {"2Th", "2 Thessalonians"},
    {"1Ti", "1 Timothy"},
    {"2Ti", "2 Timothy"},
    {"Tit", "Titus"},
    {"Phm", "Philemon"},
    {"Heb", "Hebrews"},
    {"Jas", "James"},
    {"1Pe", "1 Peter"},
    {"2Pe", "2 Peter"},
    {"1Jo", "1 John"},
    {"2Jo", "2 John"},
    {"3Jo", "3 John"},
    {"Jude", "Jude"},
    {"Re", "Revelation"},
};

constexpr BookName SPANISH[BOOK_COUNT] = {
    {"Gé", "Génesis"},
    {"Éx", "Éxodo"},
    {"Le", "Levítico"},
    {"Nú", "Números"},
    {"Dt", "Deuteronomio"},
    {"Jos", "Josué"},
    {"Jue", "Jueces"},
    {"Rut", "Rut"},
    {"1Sa", "1 Samuel"},
    {"2Sa", "2 Samuel"},
    {"1Re", "1 Reyes"},
    {"2Re", "2 Reyes"},
    {"1Cr", "1 Crónicas"},
    {"2Cr", "2 Crónicas"},
    {"Esd", "Esdras"},
    {"Ne", "Nehemías"},
    {"Est", "Ester"},
    {"Job", "Job"},
    {"Sl", "Salmos"},
    {"Pr", "Proverbios"},
    {"Ec", "Eclesiastés"},
    {"Can", "El Cantar de los Cantares"},
    {"Is", "Isaías"},
    {"Jer", "Jeremías"},
    {"Lam", "Lamentaciones"},
    {"Eze", "Ezequiel"},
    {"Da", "Daniel"},
    {"Os", "Oseas"},
    {"Joe", "Joel"},
    {"Am", "Amós"},
    {"Abd", "Abdías"},
    {"Jon", "Jonás"},
    {"Miq", "Miqueas"},
    {"Na", "Nahúm"},
    {"Hab", "Habacuc"},
    {"Sof", "Sofonías"},
    {"Ag", "Ageo"},
    {"Zac", "Zacarías"},
    {"Mal", "Malaquías"},
    {"Mt", "Mateo"},
    {"Mr", "Marcos"},
    {"Lu", "Lucas"},
    {"Jn", "Juan"},
    {"Hch", "Hechos"},
    {"Ro", "Romanos"},
    {"1Co", "1 Corintios"},
    {"2Co", "2 Corintios"},
    {"Gál", "Gálatas"},
    {"Ef", "Efesios"},
    {"Flp", "Filipenses"},
    {"Col", "Colosenses"},
    {"1Te", "1 Tesalonicenses"},
    {"2Te", "2 Tesalonicenses"},
    {"1Ti", "1 Timoteo"},
    {"2Ti", "2 Timoteo"},
    {"Tit", "Tito"},
    {"Flm", "Filemón"},
    {"Heb", "Hebreos"},
    {"Snt", "Santiago"},
    {"1Pe", "1 Pedro"},
    {"2Pe", "2 Pedro"},
    {"1Jn", "1 Juan"},
    {"2Jn", "2 Juan"},
    {"3Jn", "3 Juan"},
    {"Jud", "Judas"},
    {"Ap", "Apocalipsis"},
};

}  // namespace

const BookName& bookName(const Language language, const uint8_t book) {
  return (language == Language::Spanish ? SPANISH : ENGLISH)[book - 1];
}

const char* partName(const Language language, const uint8_t book) {
  const bool hebrew = book <= HEBREW_BOOK_COUNT;
  if (language == Language::Spanish) return hebrew ? "Escrituras Hebreoarameas" : "Escrituras Griegas Cristianas";
  return hebrew ? "Hebrew-Aramaic Scriptures" : "Christian Greek Scriptures";
}

uint8_t chapterCount(const uint8_t book) { return CHAPTERS[book - 1]; }

uint16_t chapterIndex(const uint8_t book, const uint8_t chapter) {
  uint16_t index = chapter - 1;
  for (uint8_t b = 1; b < book; ++b) index += CHAPTERS[b - 1];
  return index;
}

}  // namespace bible
