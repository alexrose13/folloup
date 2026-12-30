#include <algorithm>

#include "book_text/book_font.h"
#include "book_text/utf8.h"

namespace book_text {
namespace {

constexpr uint16_t kAsciiGlyphs = 0x7F - 0x20;

const char* FoldCodepoint(uint32_t codepoint)
{
    // U+00C0 to U+017F, one base letter each; the two-letter cases are handled below.
    static constexpr char kLatin[] =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty"
        "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
        "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
    static_assert(sizeof(kLatin) - 1 == 0x180 - 0xC0);
    static thread_local char single[2] = {};

    switch (codepoint) {
        case 0x00AD:  // soft hyphen
        case 0x200B:
        case 0x200C:
        case 0x200D:
        case 0x2060:
        case 0xFEFF:
            return "";
        case 0x00C6:
            return "AE";
        case 0x00E6:
            return "ae";
        case 0x0152:
            return "OE";
        case 0x0153:
            return "oe";
        case 0x00DF:
            return "ss";
        case 0x00A9:
            return "(c)";
        case 0x00AB:
        case 0x00BB:
        case 0x201C:
        case 0x201D:
        case 0x201E:
        case 0x2033:
            return "\"";
        case 0x2018:
        case 0x2019:
        case 0x201A:
        case 0x2032:
        case 0x2039:
        case 0x203A:
        case 0x02BC:
            return "'";
        case 0x2010:
        case 0x2011:
        case 0x2012:
        case 0x2013:
        case 0x2014:
        case 0x2015:
        case 0x2212:
            return "-";
        case 0x00B7:
        case 0x2022:
            return "*";
        case 0x2026:
            return "...";
        case 0x2122:
            return "(TM)";
        default:
            break;
    }
    if (codepoint >= 0xC0 && codepoint < 0x180) {
        single[0] = kLatin[codepoint - 0xC0];
        return single;
    }
    return "?";
}

bool IsSpace(uint32_t codepoint)
{
    return codepoint <= 0x20 || codepoint == 0xA0 || (codepoint >= 0x2000 && codepoint <= 0x200A) ||
           codepoint == 0x202F || codepoint == 0x205F || codepoint == 0x3000;
}

// Takes no space and draws nothing: accents meant to sit on the letter before, which these fonts
// can't stack, and invisible joiners.
bool IsZeroWidth(uint32_t codepoint)
{
    return (codepoint >= 0x0300 && codepoint <= 0x036F) ||
           (codepoint >= 0x200B && codepoint <= 0x200F) || codepoint == 0x2060 ||
           codepoint == 0xFE0F || codepoint == 0xFEFF;
}

constexpr BookGlyph kZeroWidthGlyph = {};

}  // namespace

const BookGlyph* FindBookGlyph(const BookFont& font, uint32_t codepoint)
{
    if (codepoint >= 0x20 && codepoint < 0x7F) {
        return &font.glyphs[codepoint - 0x20];
    }
    if (IsSpace(codepoint)) {
        return &font.glyphs[0];
    }
    if (IsZeroWidth(codepoint)) {
        return &kZeroWidthGlyph;
    }
    if (codepoint == 0x2010 || codepoint == 0x2011) {
        return &font.glyphs['-' - 0x20];
    }
    if (codepoint == 0x2012 || codepoint == 0x2015) {
        codepoint = codepoint == 0x2012 ? 0x2013 : 0x2014;
    }
    if (codepoint == 0x02BC) {
        codepoint = 0x2019;
    }
    const uint16_t* begin = font.codepoints + kAsciiGlyphs;
    const uint16_t* end = font.codepoints + font.glyph_count;
    const uint16_t* found = std::lower_bound(begin, end, codepoint);
    if (found == end || *found != codepoint) {
        return &font.glyphs[font.glyph_count - 1];
    }
    return &font.glyphs[found - font.codepoints];
}

uint32_t DecodeUtf8(std::string_view text, size_t* pos)
{
    const auto byte_at = [&text](size_t index) {
        return static_cast<uint8_t>(text[index]);
    };
    const uint8_t first = byte_at((*pos)++);
    if (first < 0x80) {
        return first;
    }
    int extra = 0;
    uint32_t value = 0;
    uint32_t minimum = 0;
    if ((first & 0xE0) == 0xC0) {
        extra = 1;
        value = first & 0x1F;
        minimum = 0x80;
    } else if ((first & 0xF0) == 0xE0) {
        extra = 2;
        value = first & 0x0F;
        minimum = 0x800;
    } else if ((first & 0xF8) == 0xF0) {
        extra = 3;
        value = first & 0x07;
        minimum = 0x10000;
    } else {
        return first;
    }
    if (*pos + extra > text.size()) {
        return first;
    }
    for (int index = 0; index < extra; ++index) {
        const uint8_t next = byte_at(*pos + index);
        if ((next & 0xC0) != 0x80) {
            return first;
        }
        value = (value << 6) | (next & 0x3F);
    }
    if (value < minimum || value > 0x10FFFF) {
        return first;
    }
    *pos += extra;
    return value;
}

size_t EncodeUtf8(uint32_t codepoint, char out[4])
{
    if (codepoint < 0x80) {
        out[0] = static_cast<char>(codepoint);
        return 1;
    }
    if (codepoint < 0x800) {
        out[0] = static_cast<char>(0xC0 | (codepoint >> 6));
        out[1] = static_cast<char>(0x80 | (codepoint & 0x3F));
        return 2;
    }
    if (codepoint < 0x10000) {
        out[0] = static_cast<char>(0xE0 | (codepoint >> 12));
        out[1] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
        out[2] = static_cast<char>(0x80 | (codepoint & 0x3F));
        return 3;
    }
    out[0] = static_cast<char>(0xF0 | ((codepoint >> 18) & 0x07));
    out[1] = static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
    out[2] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
    out[3] = static_cast<char>(0x80 | (codepoint & 0x3F));
    return 4;
}

std::string FoldToAscii(std::string_view text)
{
    std::string out;
    bool pending_space = false;
    for (size_t pos = 0; pos < text.size();) {
        const uint32_t codepoint = DecodeUtf8(text, &pos);
        if (IsSpace(codepoint)) {
            pending_space = !out.empty();
            continue;
        }
        if (pending_space) {
            out += ' ';
            pending_space = false;
        }
        if (codepoint < 0x7F) {
            out += static_cast<char>(codepoint);
        } else {
            out += FoldCodepoint(codepoint);
        }
    }
    return out;
}

}  // namespace book_text
