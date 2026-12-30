#ifndef BOOK_TEXT_PAGE_CONTENT_H_
#define BOOK_TEXT_PAGE_CONTENT_H_

#include <cstdint>
#include <string>
#include <vector>

namespace book_text {

// A run of text in one font, positioned relative to the page's text area.
struct PageRun {
    int16_t x = 0;
    int16_t baseline = 0;
    uint8_t size_index = 0;
    uint8_t style = 0;
    uint32_t text_offset = 0;
    uint32_t text_length = 0;
};

// One laid-out page, ready to draw.
struct PageContent {
    std::string text = {};
    std::vector<PageRun> runs = {};
};

}  // namespace book_text

#endif  // BOOK_TEXT_PAGE_CONTENT_H_
