#include "render_utils.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

namespace epaper_ui {

namespace {

void DrawRawPixel(uint8_t* framebuffer, int raw_width, int raw_height, int x, int y, bool black)
{
    if (framebuffer == nullptr || x < 0 || y < 0 || x >= raw_width || y >= raw_height) {
        return;
    }

    const size_t bytes_per_row = static_cast<size_t>(raw_width / 8);
    const size_t index = static_cast<size_t>(y) * bytes_per_row + static_cast<size_t>(x / 8);
    const uint8_t mask = static_cast<uint8_t>(0x80U >> (x & 0x07));
    if (black) {
        framebuffer[index] &= static_cast<uint8_t>(~mask);
    } else {
        framebuffer[index] |= mask;
    }
}

// Portrait pixels are 90 degrees off the framebuffer: one portrait column is one raw row, so
// a vertical portrait run is a run of consecutive bits. Fills go through here a byte at a
// time; the same fills done a pixel at a time took most of a second per screen on the board.
// Every dither tone repeats within 8 pixels, so one byte pattern covers the whole run.
void FillPortraitColumn(uint8_t* framebuffer,
                        int raw_width,
                        int raw_height,
                        int portrait_width,
                        int portrait_height,
                        int x,
                        int y_begin,
                        int y_end,
                        uint8_t tone)
{
    const int raw_y = raw_height - 1 - x;
    y_begin = std::max(0, y_begin);
    y_end = std::min({y_end, portrait_height, raw_width});
    if (framebuffer == nullptr || x < 0 || x >= portrait_width || raw_y < 0 ||
        raw_y >= raw_height || y_begin >= y_end) {
        return;
    }

    uint8_t pattern = 0;  // set bits are white, as in the framebuffer
    for (int bit = 0; bit < 8; ++bit) {
        if (!ShouldDrawBlackForTone(x, bit, tone)) {
            pattern |= static_cast<uint8_t>(0x80U >> bit);
        }
    }

    uint8_t* row = framebuffer + static_cast<size_t>(raw_y) * static_cast<size_t>(raw_width / 8);
    const auto blend = [&](int byte_index, uint8_t mask) {
        row[byte_index] = static_cast<uint8_t>((row[byte_index] & ~mask) | (pattern & mask));
    };
    const int first_byte = y_begin / 8;
    const int last_byte = (y_end - 1) / 8;
    const uint8_t first_mask = static_cast<uint8_t>(0xFFU >> (y_begin & 7));
    const uint8_t last_mask = static_cast<uint8_t>(0xFFU << (7 - ((y_end - 1) & 7)));
    if (first_byte == last_byte) {
        blend(first_byte, first_mask & last_mask);
        return;
    }
    blend(first_byte, first_mask);
    std::memset(row + first_byte + 1, pattern, static_cast<size_t>(last_byte - first_byte - 1));
    blend(last_byte, last_mask);
}

bool AssetPixelSet(const EmbeddedImageAsset& asset, int x, int y)
{
    if (asset.data == nullptr || x < 0 || y < 0 || x >= asset.width || y >= asset.height) {
        return false;
    }

    const size_t byte_index =
        static_cast<size_t>(y) * asset.stride_bytes + static_cast<size_t>(x / 8);
    const uint8_t bit_mask = static_cast<uint8_t>(0x80U >> (x & 0x07));
    return (asset.data[byte_index] & bit_mask) != 0;
}

// How many pixels a rounded rect's corners cut off each end of column `x`. The shape is
// symmetric, so column x covers rows [inset, height - inset).
int RoundedColumnInset(int width, int height, int radius, int x)
{
    const int r = std::max(0, std::min(radius, std::min(width, height) / 2));
    if (r <= 0 || (x >= r && x < width - r)) {
        return 0;
    }
    const int dx = x < r ? r - 1 - x : x - (width - r);
    const int limit = ((r - 1) * (r - 1)) + (r - 1) - (dx * dx);
    int dy = r - 1;
    while (dy > 0 && dy * dy > limit) {
        --dy;
    }
    return r - 1 - dy;
}

}  // namespace

int ClampPositive(int value)
{
    return std::max(0, value);
}

int CenterOffset(int container_size, int item_size)
{
    return std::max(0, (container_size - item_size) / 2);
}

std::vector<std::string> WrapTextToWidth(design::TypographyRole role,
                                         const std::string& text,
                                         int max_width)
{
    std::vector<std::string> lines;
    if (text.empty()) {
        return lines;
    }
    if (max_width <= 0 || MeasureText(role, text) <= max_width) {
        lines.push_back(text);
        return lines;
    }

    size_t start = 0;
    while (start < text.size()) {
        while (start < text.size() && text[start] == ' ') {
            ++start;
        }
        if (start >= text.size()) {
            break;
        }

        size_t best_end = start;
        size_t pos = start;
        while (pos < text.size()) {
            size_t word_end = text.find(' ', pos);
            if (word_end == std::string::npos) {
                word_end = text.size();
            }
            if (MeasureText(role, text.substr(start, word_end - start)) > max_width) {
                if (best_end == start) {
                    best_end = word_end;  // a single word longer than the line: keep it whole
                }
                break;
            }
            best_end = word_end;
            if (word_end >= text.size()) {
                break;
            }
            pos = word_end + 1;
        }

        lines.push_back(text.substr(start, best_end - start));
        start = best_end + (best_end < text.size() ? 1 : 0);
    }
    return lines;
}

std::string FitLabelText(design::TypographyRole role, const std::string& text, int max_width)
{
    if (text.empty() || max_width <= 0) {
        return {};
    }
    if (MeasureText(role, text) <= max_width) {
        return text;
    }
    constexpr const char* kEllipsis = "...";
    if (MeasureText(role, kEllipsis) > max_width) {
        return {};
    }
    for (size_t length = text.size(); length > 0; --length) {
        const std::string candidate = text.substr(0, length) + kEllipsis;
        if (MeasureText(role, candidate) <= max_width) {
            return candidate;
        }
    }
    return kEllipsis;
}

bool ShouldDrawBlackForTone(int x, int y, uint8_t tone)
{
    if (tone <= design::color::kGray1) {
        return true;
    }
    if (tone <= design::color::kGray2) {
        return ((x + y) & 1) == 0;
    }
    if (tone < design::color::kGray4) {
        // 25% coverage, dispersed diagonally rather than as a (x%2==0 && y%2==0) lattice.
        //
        // DrawPortraitPixel maps portrait x onto the panel's gate line (raw_y). Under the old
        // lattice every odd gate line was left completely empty while even ones carried 50%
        // black, so a large fill drove the panel with a gate-periodic pattern that the partial
        // waveform could not settle evenly -- that was the WiFi page banding. It is also why an
        // isolated sparse-dither glyph would not develop until a later refresh (see the
        // carousel::kDisabledControlColor note in design_tokens.h).
        //
        // (x + y) % 4 gives every gate line and every source line exactly 25% coverage, just
        // phase-shifted, so no line is starved and nothing aligns with the drive axes.
        return ((x + y) & 3) == 0;
    }
    return false;
}

void DrawPortraitPixel(uint8_t* framebuffer,
                       int raw_width,
                       int raw_height,
                       int portrait_width,
                       int portrait_height,
                       int x,
                       int y,
                       bool black)
{
    if (x < 0 || y < 0 || x >= portrait_width || y >= portrait_height) {
        return;
    }

    const int raw_x = y;
    const int raw_y = raw_height - 1 - x;
    DrawRawPixel(framebuffer, raw_width, raw_height, raw_x, raw_y, black);
}

void FillPortraitRect(uint8_t* framebuffer,
                      int raw_width,
                      int raw_height,
                      int portrait_width,
                      int portrait_height,
                      const UiRect& rect,
                      uint8_t tone)
{
    for (int col = 0; col < rect.width; ++col) {
        FillPortraitColumn(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           rect.x + col, rect.y, rect.bottom(), tone);
    }
}

void DrawPortraitBorder(uint8_t* framebuffer,
                        int raw_width,
                        int raw_height,
                        int portrait_width,
                        int portrait_height,
                        const UiRect& rect,
                        int thickness,
                        uint8_t tone)
{
    if (rect.IsEmpty() || thickness <= 0) {
        return;
    }

    FillPortraitRect(framebuffer,
                     raw_width,
                     raw_height,
                     portrait_width,
                     portrait_height,
                     {rect.x, rect.y, rect.width, std::min(thickness, rect.height)},
                     tone);
    FillPortraitRect(framebuffer,
                     raw_width,
                     raw_height,
                     portrait_width,
                     portrait_height,
                     {rect.x,
                      rect.bottom() - std::min(thickness, rect.height),
                      rect.width,
                      std::min(thickness, rect.height)},
                     tone);
    FillPortraitRect(framebuffer,
                     raw_width,
                     raw_height,
                     portrait_width,
                     portrait_height,
                     {rect.x, rect.y, std::min(thickness, rect.width), rect.height},
                     tone);
    FillPortraitRect(framebuffer,
                     raw_width,
                     raw_height,
                     portrait_width,
                     portrait_height,
                     {rect.right() - std::min(thickness, rect.width),
                      rect.y,
                      std::min(thickness, rect.width),
                      rect.height},
                     tone);
}

void FillRoundedPortraitRect(uint8_t* framebuffer,
                             int raw_width,
                             int raw_height,
                             int portrait_width,
                             int portrait_height,
                             const UiRect& rect,
                             int radius,
                             uint8_t tone)
{
    for (int col = 0; col < rect.width; ++col) {
        const int inset = RoundedColumnInset(rect.width, rect.height, radius, col);
        FillPortraitColumn(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           rect.x + col, rect.y + inset, rect.bottom() - inset, tone);
    }
}

void DrawRoundedPortraitBorder(uint8_t* framebuffer,
                               int raw_width,
                               int raw_height,
                               int portrait_width,
                               int portrait_height,
                               const UiRect& rect,
                               int radius,
                               int thickness,
                               uint8_t tone)
{
    if (rect.IsEmpty() || thickness <= 0) {
        return;
    }

    const int border = std::min(thickness, std::min(rect.width, rect.height) / 2);
    if (border <= 0) {
        return;
    }

    const int inner_width = rect.width - (2 * border);
    const int inner_height = rect.height - (2 * border);
    const int inner_radius = std::max(0, radius - border);
    for (int col = 0; col < rect.width; ++col) {
        const int px = rect.x + col;
        const int inset = RoundedColumnInset(rect.width, rect.height, radius, col);
        const int top = rect.y + inset;
        const int bottom = rect.bottom() - inset;
        const int inner_col = col - border;
        if (inner_height <= 0 || inner_col < 0 || inner_col >= inner_width) {
            FillPortraitColumn(framebuffer, raw_width, raw_height, portrait_width, portrait_height, px,
                               top, bottom, tone);
            continue;
        }
        const int inner_inset =
            RoundedColumnInset(inner_width, inner_height, inner_radius, inner_col);
        const int inner_top = rect.y + border + inner_inset;
        const int inner_bottom = rect.y + border + inner_height - inner_inset;
        FillPortraitColumn(framebuffer, raw_width, raw_height, portrait_width, portrait_height, px, top,
                           std::min(inner_top, bottom), tone);
        FillPortraitColumn(framebuffer, raw_width, raw_height, portrait_width, portrait_height, px,
                           std::max(inner_bottom, top), bottom, tone);
    }
}

void DrawPortraitMonoAsset(uint8_t* framebuffer,
                           int raw_width,
                           int raw_height,
                           int portrait_width,
                           int portrait_height,
                           int x,
                           int y,
                           const EmbeddedImageAsset* asset,
                           uint8_t tone)
{
    if (framebuffer == nullptr || asset == nullptr || asset->data == nullptr || asset->format != ImageFormat::kMono1) {
        return;
    }

    for (int row = 0; row < asset->height; ++row) {
        for (int col = 0; col < asset->width; ++col) {
            // Icons are mostly empty; step over blank bytes whole.
            if ((col & 7) == 0 &&
                asset->data[static_cast<size_t>(row) * asset->stride_bytes + col / 8] == 0) {
                col += 7;
                continue;
            }
            if (!AssetPixelSet(*asset, col, row)) {
                continue;
            }

            const int px = x + col;
            const int py = y + row;
            DrawPortraitPixel(framebuffer,
                              raw_width,
                              raw_height,
                              portrait_width,
                              portrait_height,
                              px,
                              py,
                              ShouldDrawBlackForTone(px, py, tone));
        }
    }
}

void DrawScaledPortraitMonoAsset(uint8_t* framebuffer,
                                 int raw_width,
                                 int raw_height,
                                 int portrait_width,
                                 int portrait_height,
                                 const UiRect& dest,
                                 const EmbeddedImageAsset* asset,
                                 uint8_t tone)
{
    if (framebuffer == nullptr || asset == nullptr || asset->format != ImageFormat::kMono1 ||
        dest.width <= 0 || dest.height <= 0 || asset->width == 0 || asset->height == 0) {
        return;
    }

    for (int y = 0; y < dest.height; ++y) {
        const int source_y = std::min<int>(
            asset->height - 1, static_cast<int>(static_cast<int64_t>(y) * asset->height / dest.height));
        for (int x = 0; x < dest.width; ++x) {
            const int source_x = std::min<int>(
                asset->width - 1, static_cast<int>(static_cast<int64_t>(x) * asset->width / dest.width));
            if (!AssetPixelSet(*asset, source_x, source_y)) {
                continue;
            }
            const int px = dest.x + x;
            const int py = dest.y + y;
            DrawPortraitPixel(framebuffer, raw_width, raw_height, portrait_width, portrait_height, px,
                              py, ShouldDrawBlackForTone(px, py, tone));
        }
    }
}

void DrawTypographyText(uint8_t* framebuffer,
                        int raw_width,
                        int raw_height,
                        int portrait_width,
                        int portrait_height,
                        int x,
                        int y,
                        std::string_view text,
                        design::TypographyRole role,
                        uint8_t tone)
{
    DrawText(
        [&](int px, int py, uint8_t color) {
            DrawPortraitPixel(framebuffer,
                              raw_width,
                              raw_height,
                              portrait_width,
                              portrait_height,
                              px,
                              py,
                              ShouldDrawBlackForTone(px, py, color));
        },
        x,
        y,
        text,
        tone,
        role);
}

}  // namespace epaper_ui
