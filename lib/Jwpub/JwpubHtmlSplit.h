#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// Cuts simplified XHTML (see JwpubHtmlSimplifier) into parts the styled viewer can lay out.
// A study article is longer than the viewer's limit for styled text.
namespace jwpub {

// Writes part `index` of `html` into `out` and returns how many parts there are. Parts start
// at a paragraph, heading or list, preferably a subheading, and each is well-formed: elements
// open across a cut are closed and opened again. A block longer than `maxBytes` stays whole.
int htmlPart(std::string_view html, size_t maxBytes, int index, std::string& out);

}  // namespace jwpub
