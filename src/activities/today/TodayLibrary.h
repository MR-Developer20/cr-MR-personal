#pragma once

#include <BibleBooks.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// What the Today screens share: the language of the texts and the publications in its folder,
// /jwpub/E or /jwpub/S.
namespace today {

// The language is kept in APP_STATE, so it survives leaving Today and turning the device off.
bible::Language language();
void switchLanguage();  // to the other one, and saves it

char languageCode();  // 'E' or 'S', as in the folder and file names

// Today's local date as YYYYMMDD, or 0 while the clock has never been set.
uint32_t localDateToday();

// Fills a "file missing" string, whose two %c stand for languageCode().
std::string missingFileMessage(const char* format);

// Paths of the files in the language's folder whose names `matches` accepts.
std::vector<std::string> findFiles(bool (*matches)(std::string_view name));

}  // namespace today
