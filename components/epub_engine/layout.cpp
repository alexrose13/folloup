#include "epub_engine/layout.h"

#include <algorithm>

#include "book_text/book_font.h"
#include "book_text/utf8.h"

namespace epub_engine {
namespace {

using book_text::BookFont;
using book_text::kStyleBold;
using book_text::kStyleSuperscript;

constexpr uint32_t kSoftHyphen = 0xAD;
constexpr int kIndentWidth = 24;

struct Line {
    uint32_t begin = 0;
    uint32_t end = 0;   // end of the visible text
    uint32_t next = 0;  // where the following line starts
    int width = 0;
    bool hyphenated = false;
};

int BlockSizeIndex(const Block& block, int size_index)
{
    const int step = block.kind == BlockKind::kHeading1   ? 2
                     : block.kind == BlockKind::kHeading2 ? 1
                                                          : 0;
    return std::min(size_index + step, book_text::kBookFontSizeCount - 1);
}

bool IsHeading(const Block& block)
{
    return block.kind == BlockKind::kHeading1 || block.kind == BlockKind::kHeading2 ||
           block.kind == BlockKind::kHeading3;
}

int LineHeight(int size_index)
{
    return book_text::GetBookFont(size_index, 0).line_height;
}

// Walks the style runs alongside the text.
class StyleCursor {
public:
    StyleCursor(const std::vector<StyleRun>& runs, uint32_t offset) : runs_(runs)
    {
        const auto after = std::upper_bound(
            runs.begin(), runs.end(), offset,
            [](uint32_t value, const StyleRun& run) { return value < run.offset; });
        next_ = static_cast<size_t>(after - runs.begin());
    }

    uint8_t StyleAt(uint32_t offset)
    {
        while (next_ < runs_.size() && runs_[next_].offset <= offset) {
            ++next_;
        }
        return next_ == 0 ? 0 : runs_[next_ - 1].style;
    }

private:
    const std::vector<StyleRun>& runs_;
    size_t next_ = 0;
};

const BookFont& FontFor(uint8_t style, int size_index)
{
    return book_text::GetBookFont(
        (style & kStyleSuperscript) != 0 ? size_index - 1 : size_index, style);
}

bool BreaksAfter(uint32_t codepoint)
{
    return codepoint == '-' || codepoint == 0x2010 || codepoint == 0x2013 || codepoint == 0x2014;
}

// Fits as much of the block as possible from `begin`, breaking at spaces, dashes and soft
// hyphens, or inside a word that is wider than the whole line.
Line MeasureLine(std::string_view text, const Block& block, StyleCursor* styles, uint32_t begin,
                 int size_index, int max_width)
{
    Line best = {};
    bool has_best = false;
    int width = 0;
    size_t pos = begin;
    while (pos < block.end) {
        const uint32_t at = static_cast<uint32_t>(pos);
        const uint32_t codepoint = book_text::DecodeUtf8(text.substr(0, block.end), &pos);
        const BookFont& font = FontFor(styles->StyleAt(at), size_index);
        if (codepoint == kSoftHyphen) {
            const int hyphenated_width = width + book_text::FindBookGlyph(font, '-')->advance;
            if (hyphenated_width <= max_width && at > begin) {
                best = {begin, at, static_cast<uint32_t>(pos), hyphenated_width, true};
                has_best = true;
            }
            continue;
        }
        if (codepoint == ' ' && at > begin && text[at - 1] != ' ') {
            size_t after = pos;
            while (after < block.end && text[after] == ' ') {
                ++after;
            }
            best = {begin, at, static_cast<uint32_t>(after), width, false};
            has_best = true;
        }
        const int advance = book_text::FindBookGlyph(font, codepoint)->advance;
        if (width + advance > max_width && at > begin) {
            return has_best ? best : Line{begin, at, at, width, false};
        }
        width += advance;
        if (BreaksAfter(codepoint) && pos < block.end) {
            best = {begin, static_cast<uint32_t>(pos), static_cast<uint32_t>(pos), width, false};
            has_best = true;
        }
    }
    return {begin, block.end, block.end, width, false};
}

// Places lines from `start` until the page is full, calling emit(block, line, x, baseline) for
// each. Returns the offset of the next page, or the end of the text.
template <typename Emit>
uint32_t WalkPage(const ChapterText& chapter, const PageStyle& style, uint32_t start, Emit&& emit)
{
    const std::string_view text = chapter.text.view();
    const auto first = std::upper_bound(
        chapter.blocks.begin(), chapter.blocks.end(), start,
        [](uint32_t value, const Block& block) { return value < block.end; });
    StyleCursor styles(chapter.styles, start);
    const int body_height = LineHeight(style.size_index);
    int y = 0;
    uint32_t position = start;
    for (auto block = first; block != chapter.blocks.end(); ++block) {
        position = std::max(position, block->begin);
        const int size_index = BlockSizeIndex(*block, style.size_index);
        const int line_height = LineHeight(size_index);
        const int indent = block->indent * kIndentWidth;
        const int max_width = std::max(style.width - indent, style.width / 3);
        if (y > 0 && position == block->begin && !block->continuation) {
            y += IsHeading(*block)                            ? body_height
                 : block->kind == BlockKind::kPreformatted ? 0
                                                              : body_height * 2 / 5;
        }
        // Keep a heading with the start of what it introduces.
        const int keep_together = IsHeading(*block) ? 2 * body_height : 0;
        while (position < block->end) {
            if (y > 0 && y + line_height + keep_together > style.height) {
                return position;
            }
            // Measuring looks past the end of the line, so it gets its own cursor.
            StyleCursor ahead = styles;
            const Line line =
                MeasureLine(text, *block, &ahead, position, size_index, max_width);
            const int x =
                indent + (block->centered ? std::max(0, (max_width - line.width) / 2) : 0);
            emit(*block, line, size_index, x,
                 y + book_text::GetBookFont(size_index, 0).ascent, &styles);
            y += line_height;
            position = line.next;
        }
    }
    return static_cast<uint32_t>(text.size());
}

}  // namespace

std::vector<uint32_t> Paginate(const ChapterText& chapter, const PageStyle& style)
{
    std::vector<uint32_t> starts = {0};
    const uint32_t end = static_cast<uint32_t>(chapter.text.size());
    const auto ignore = [](const Block&, const Line&, int, int, int, StyleCursor*) {};
    for (uint32_t position = WalkPage(chapter, style, 0, ignore); position < end;) {
        starts.push_back(position);
        position = WalkPage(chapter, style, position, ignore);
    }
    return starts;
}

int PageForOffset(const std::vector<uint32_t>& page_starts, uint32_t offset)
{
    const auto after = std::upper_bound(page_starts.begin(), page_starts.end(), offset);
    return std::max(0, static_cast<int>(after - page_starts.begin()) - 1);
}

book_text::PageContent BuildPage(const ChapterText& chapter, const PageStyle& style,
                                 uint32_t page_start)
{
    book_text::PageContent page = {};
    page.text.reserve(2560);
    const std::string_view text = chapter.text.view();
    WalkPage(chapter, style, page_start,
             [&](const Block&, const Line& line, int size_index, int x, int baseline,
                 StyleCursor* styles) {
                 book_text::PageRun run = {};
                 int run_style = -1;
                 const auto finish_run = [&]() {
                     run.text_length =
                         static_cast<uint32_t>(page.text.size()) - run.text_offset;
                     if (run_style >= 0 && run.text_length > 0) {
                         page.runs.push_back(run);
                     }
                 };
                 size_t pos = line.begin;
                 while (pos < line.end) {
                     const size_t at = pos;
                     const uint32_t codepoint =
                         book_text::DecodeUtf8(text.substr(0, line.end), &pos);
                     if (codepoint == kSoftHyphen) {
                         continue;
                     }
                     const uint8_t glyph_style = styles->StyleAt(static_cast<uint32_t>(at));
                     const BookFont& font = FontFor(glyph_style, size_index);
                     if (run_style != glyph_style) {
                         finish_run();
                         run_style = glyph_style;
                         const bool raised = (glyph_style & kStyleSuperscript) != 0;
                         run.x = static_cast<int16_t>(x);
                         run.baseline = static_cast<int16_t>(raised ? baseline - font.size / 3
                                                                    : baseline);
                         run.size_index =
                             static_cast<uint8_t>(std::max(0, raised ? size_index - 1 : size_index));
                         run.style = glyph_style & (kStyleBold | book_text::kStyleItalic);
                         run.text_offset = static_cast<uint32_t>(page.text.size());
                     }
                     page.text.append(text.substr(at, pos - at));
                     x += book_text::FindBookGlyph(font, codepoint)->advance;
                 }
                 if (line.hyphenated && run_style >= 0) {
                     page.text += '-';
                 }
                 finish_run();
             });
    return page;
}

}  // namespace epub_engine
