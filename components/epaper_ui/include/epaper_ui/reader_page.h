#ifndef EPAPER_UI_READER_PAGE_H_
#define EPAPER_UI_READER_PAGE_H_

#include <cstdint>
#include <memory>
#include <string>

#include "book_text/page_content.h"
#include "epaper_ui/overlay_geometry.h"

namespace epaper_ui {

// A full-screen book page. It leaves out the status bar and footer to give the text the space.
struct ReaderPageState {
    // Shared, not copied: every render copies the state of every page.
    std::shared_ptr<const book_text::PageContent> content = nullptr;
    std::string position_text = {};  // bottom left
    std::string percent_text = {};   // bottom right
    uint32_t page_serial = 0;        // see display_service::ShownReaderPage
};

// Where the page's text goes; the layout engine fills exactly this box.
UiRect ReaderTextArea(int portrait_width, int portrait_height);

void DrawReaderPage(uint8_t* framebuffer,
                    int raw_width,
                    int raw_height,
                    int portrait_width,
                    int portrait_height,
                    const ReaderPageState& state);

}  // namespace epaper_ui

#endif  // EPAPER_UI_READER_PAGE_H_
