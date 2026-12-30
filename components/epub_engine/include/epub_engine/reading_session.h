#ifndef EPUB_ENGINE_READING_SESSION_H_
#define EPUB_ENGINE_READING_SESSION_H_

#include <cstdint>
#include <vector>

#include "book_text/page_content.h"
#include "epub_engine/book.h"
#include "epub_engine/layout.h"

namespace epub_engine {

// A place in a book that survives a change of text size.
struct Position {
    int section = 0;
    uint32_t offset = 0;
};

// An open book and the page being read. Holds one section in memory at a time. When a call fails,
// the session stays on the page it was on.
class ReadingSession {
public:
    // Opens at `start`, or as near to it as the book allows. kNotFound when the book has no text.
    Status Open(ReadAtFn read_at, uint32_t file_size, const PageStyle& style, Position start);
    // Moves by pages, crossing into other sections and stopping at either end of the book.
    Status Turn(int delta);
    // `index` is into book().contents().
    Status GoToContents(int index);
    void SetSize(int size_index);

    const Book& book() const { return book_; }
    int size_index() const { return style_.size_index; }
    Position position() const { return {section_, page_starts_[page_]}; }
    book_text::PageContent BuildCurrentPage() const;
    // Both count within the current section, from 0.
    int page() const { return page_; }
    int page_count() const { return static_cast<int>(page_starts_.size()); }
    int percent() const;
    // The contents entry the current page falls under, or -1 before the first.
    int CurrentContents() const;

private:
    Status LoadReadable(int section, ChapterText* out) const;
    // Finds the nearest section with text from `section`, stepping by `direction`.
    Status FindReadable(int section, int direction, int* found, ChapterText* out) const;
    void Enter(int section, ChapterText chapter);

    Book book_ = {};
    PageStyle style_ = {};
    ChapterText chapter_ = {};
    std::vector<uint32_t> page_starts_ = {0};
    int section_ = 0;
    int page_ = 0;
};

}  // namespace epub_engine

#endif  // EPUB_ENGINE_READING_SESSION_H_
