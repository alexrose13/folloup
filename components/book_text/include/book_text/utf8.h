#ifndef BOOK_TEXT_UTF8_H_
#define BOOK_TEXT_UTF8_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace book_text {

// Decodes the character at *pos and advances past it. *pos must be below text.size(). A byte that
// is not valid UTF-8 is read as Latin-1, so mislabelled books stay mostly readable.
uint32_t DecodeUtf8(std::string_view text, size_t* pos);
// Writes 1 to 4 bytes to out and returns the count.
size_t EncodeUtf8(uint32_t codepoint, char out[4]);
// Rewrites text for the ASCII-only interface fonts: accents dropped, curly quotes straightened,
// runs of whitespace collapsed. Characters with no sensible equivalent become '?'.
std::string FoldToAscii(std::string_view text);

}  // namespace book_text

#endif  // BOOK_TEXT_UTF8_H_
