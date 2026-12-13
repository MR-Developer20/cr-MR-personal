#pragma once

#include <string_view>

namespace FsHelpers {
inline bool hasJwpubExtension(std::string_view fileName) { return fileName.ends_with(".jwpub"); }
}  // namespace FsHelpers
