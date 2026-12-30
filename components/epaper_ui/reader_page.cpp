#include "epaper_ui/reader_page.h"

#include <algorithm>

#include "book_text/book_font.h"
#include "book_text/utf8.h"
#include "render_utils.h"

namespace epaper_ui {
namespace {

constexpr int kSideMargin = design::spacing::k24;
constexpr int kTopMargin = design::spacing::k20;
constexpr int kBottomMargin = design::spacing::k12;
constexpr int kTextFooterGap = design::spacing::k8;
constexpr auto kFooterRole = design::TypographyRole::kLabelSmall;

int FooterTop(int portrait_height)
{
    return portrait_height - kBottomMargin - LineHeight(kFooterRole);
}

struct Canvas {
    uint8_t* framebuffer;
    int raw_width;
    int raw_height;
};

// Glyph bits run down each column, and a portrait column is a run of consecutive bits in the
// framebuffer, so each source byte lands in at most two destination bytes.
void DrawBookGlyph(const Canvas& canvas, const book_text::BookFont& font,
                   const book_text::BookGlyph& glyph, int x, int baseline)
{
    const int top = baseline - glyph.top;
    const int left = x + glyph.left;
    if (top < 0 || top + glyph.height > canvas.raw_width) {
        return;
    }
    const size_t row_bytes = static_cast<size_t>(canvas.raw_width / 8);
    const int column_bytes = (glyph.height + 7) / 8;
    const int shift = top & 7;
    const uint8_t* source = font.bits + glyph.offset;
    for (int column = 0; column < glyph.width; ++column, source += column_bytes) {
        const int raw_y = canvas.raw_height - 1 - (left + column);
        if (raw_y < 0 || raw_y >= canvas.raw_height) {
            continue;
        }
        uint8_t* row = canvas.framebuffer + static_cast<size_t>(raw_y) * row_bytes;
        for (int index = 0; index < column_bytes; ++index) {
            const uint8_t ink = source[index];
            if (ink == 0) {
                continue;
            }
            const size_t target = static_cast<size_t>(top / 8 + index);
            row[target] &= static_cast<uint8_t>(~(ink >> shift));
            const uint8_t spill = static_cast<uint8_t>(ink << (8 - shift));
            if (shift != 0 && spill != 0 && target + 1 < row_bytes) {
                row[target + 1] &= static_cast<uint8_t>(~spill);
            }
        }
    }
}

void DrawContent(const Canvas& canvas, const book_text::PageContent& content, const UiRect& area)
{
    for (const book_text::PageRun& run : content.runs) {
        const book_text::BookFont& font = book_text::GetBookFont(run.size_index, run.style);
        const std::string_view text =
            std::string_view(content.text).substr(run.text_offset, run.text_length);
        int x = area.x + run.x;
        for (size_t pos = 0; pos < text.size();) {
            const book_text::BookGlyph* glyph =
                book_text::FindBookGlyph(font, book_text::DecodeUtf8(text, &pos));
            DrawBookGlyph(canvas, font, *glyph, x, area.y + run.baseline);
            x += glyph->advance;
        }
    }
}

}  // namespace

UiRect ReaderTextArea(int portrait_width, int portrait_height)
{
    return {kSideMargin, kTopMargin, std::max(0, portrait_width - (2 * kSideMargin)),
            std::max(0, FooterTop(portrait_height) - kTextFooterGap - kTopMargin)};
}

void DrawReaderPage(uint8_t* framebuffer,
                    int raw_width,
                    int raw_height,
                    int portrait_width,
                    int portrait_height,
                    const ReaderPageState& state)
{
    if (framebuffer == nullptr) {
        return;
    }
    FillPortraitRect(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                     {0, 0, portrait_width, portrait_height}, design::color::kWhite);

    const auto draw_text = [&](int x, int y, std::string_view text, design::TypographyRole role) {
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height, x, y,
                           text, role, design::color::kBlack);
    };
    const UiRect area = ReaderTextArea(portrait_width, portrait_height);

    if (state.content != nullptr) {
        DrawContent({framebuffer, raw_width, raw_height}, *state.content, area);
    }
    const int footer_y = FooterTop(portrait_height);
    draw_text(area.x, footer_y, state.position_text, kFooterRole);
    draw_text(area.right() - MeasureText(kFooterRole, state.percent_text), footer_y,
              state.percent_text, kFooterRole);
}

}  // namespace epaper_ui
