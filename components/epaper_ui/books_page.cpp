#include "epaper_ui/books_page.h"

#include <algorithm>

#include "render_utils.h"

namespace epaper_ui {
namespace {

constexpr auto kTitleRole = design::TypographyRole::kHeadingH1;
constexpr auto kMessageTitleRole = design::TypographyRole::kHeadingH2;
constexpr auto kMessageBodyRole = design::TypographyRole::kBodyLarge;
constexpr int kSideInset = design::spacing::k16;
constexpr int kTopGap = design::spacing::k24;
constexpr int kHeadingBottomPadding = design::spacing::k24;
constexpr int kListFooterGap = design::spacing::k16;

int FooterTop(int portrait_height)
{
    return portrait_height - design::global_footer::kBottomPadding -
           design::global_footer::kButtonSize;
}

SelectListStyle ListStyle(int width, int panel_height)
{
    SelectListStyle style = {};
    style.width = width;
    style.panel_height = panel_height;
    return style;
}

UiRect ListBounds(int portrait_width, int portrait_height)
{
    const int page_width = std::max(0, portrait_width - (2 * kSideInset));
    const int list_y = StatusBarHeight() + kTopGap + LineHeight(kTitleRole) + kHeadingBottomPadding;
    const int panel_height = std::max(0, FooterTop(portrait_height) - kListFooterGap - list_y);
    return SelectListPanelBounds(kSideInset, list_y, ListStyle(page_width, panel_height));
}

}  // namespace

void DrawBooksPage(uint8_t* framebuffer,
                          int raw_width,
                          int raw_height,
                          int portrait_width,
                          int portrait_height,
                          const BooksPageState& state,
                          const StatusBarState& status_bar_state,
                          const GlobalFooterState& footer_state)
{
    if (framebuffer == nullptr) {
        return;
    }

    FillPortraitRect(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                     {0, 0, portrait_width, portrait_height}, design::color::kWhite);
    DrawStatusBar(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                  status_bar_state);

    const auto draw_text = [&](int y, std::string_view text, design::TypographyRole role) {
        DrawTypographyText(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                           kSideInset, y, text, role, design::color::kBlack);
    };
    draw_text(StatusBarHeight() + kTopGap, "Books", kTitleRole);

    const UiRect list = ListBounds(portrait_width, portrait_height);
    if (state.books_list.items.empty()) {
        draw_text(list.y, state.message_title, kMessageTitleRole);
        int y = list.y + LineHeight(kMessageTitleRole) + design::spacing::k12;
        for (const std::string& line :
             WrapTextToWidth(kMessageBodyRole, state.message_body, list.width)) {
            draw_text(y, line, kMessageBodyRole);
            y += LineHeight(kMessageBodyRole);
        }
    } else {
        DrawSelectList(framebuffer, raw_width, raw_height, portrait_width, portrait_height, list.x,
                       list.y, state.books_list, ListStyle(list.width, list.height));
    }

    DrawGlobalFooter(framebuffer, raw_width, raw_height, portrait_width, portrait_height,
                     footer_state);
}

}  // namespace epaper_ui
