#ifndef EPAPER_UI_BOOKS_PAGE_H_
#define EPAPER_UI_BOOKS_PAGE_H_

#include <cstdint>
#include <string>

#include "epaper_ui/global_footer.h"
#include "epaper_ui/select_list.h"
#include "epaper_ui/status_bar.h"

namespace epaper_ui {

struct BooksPageState {
    // Only the rows near the focused one; the list scrolls the same as with all of them.
    SelectListState books_list = {};
    // Shown in place of an empty list.
    std::string message_title = {};
    std::string message_body = {};
};

void DrawBooksPage(uint8_t* framebuffer,
                          int raw_width,
                          int raw_height,
                          int portrait_width,
                          int portrait_height,
                          const BooksPageState& state,
                          const StatusBarState& status_bar_state,
                          const GlobalFooterState& footer_state);

}  // namespace epaper_ui

#endif  // EPAPER_UI_BOOKS_PAGE_H_
