#ifndef BOOK_TEXT_BOOK_FONT_H_
#define BOOK_TEXT_BOOK_FONT_H_

#include <cstdint>

// Reading fonts for books: a serif face covering accented Latin letters and typographic
// punctuation. Separate from epaper_ui's interface fonts, which only cover ASCII.
namespace book_text {

inline constexpr int kBookFontSizeCount = 4;

// Style bits. The first two pick the font, so they must match scripts/generate_book_fonts.py.
inline constexpr uint8_t kStyleBold = 1;
inline constexpr uint8_t kStyleItalic = 2;
// Smaller and raised, for footnote marks. Resolved during layout, never passed to GetBookFont.
inline constexpr uint8_t kStyleSuperscript = 4;

struct BookGlyph {
    // Byte offset into BookFont::bits. Bits run down each column, top first, and every column
    // starts on a new byte.
    uint32_t offset;
    uint8_t width;
    uint8_t height;
    int8_t left;
    int8_t top;  // rows above the baseline
    uint8_t advance;
};

struct BookFont {
    uint8_t size;
    uint8_t ascent;
    uint8_t line_height;
    uint16_t glyph_count;
    const uint16_t* codepoints;  // ascending; starts with the 95 printable ASCII characters
    const BookGlyph* glyphs;
    const uint8_t* bits;
};

const BookFont& GetBookFont(int size_index, uint8_t style);

// Never null: characters the font lacks return an outlined box. No-break and other special
// spaces return the plain space.
const BookGlyph* FindBookGlyph(const BookFont& font, uint32_t codepoint);

}  // namespace book_text

#endif  // BOOK_TEXT_BOOK_FONT_H_
