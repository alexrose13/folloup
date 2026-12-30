#ifndef EPUB_ENGINE_LAYOUT_H_
#define EPUB_ENGINE_LAYOUT_H_

#include <cstdint>
#include <vector>

#include "book_text/page_content.h"
#include "epub_engine/chapter.h"

namespace epub_engine {

struct PageStyle {
    int width = 0;
    int height = 0;
    int size_index = 1;  // book_text font size

    bool operator==(const PageStyle& other) const
    {
        return width == other.width && height == other.height && size_index == other.size_index;
    }
};

// Text offsets at which each page starts. Never empty: a chapter with no text has one blank page.
std::vector<uint32_t> Paginate(const ChapterText& chapter, const PageStyle& style);
// The page containing `offset`.
int PageForOffset(const std::vector<uint32_t>& page_starts, uint32_t offset);
// Lays out one page. `page_start` must come from Paginate() with the same style.
book_text::PageContent BuildPage(const ChapterText& chapter, const PageStyle& style,
                                 uint32_t page_start);

}  // namespace epub_engine

#endif  // EPUB_ENGINE_LAYOUT_H_
