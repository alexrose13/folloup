#ifndef BOOK_SERVICE_H_
#define BOOK_SERVICE_H_

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "book_text/book_font.h"
#include "book_text/page_content.h"
#include "esp_err.h"

// The books on the SD card and the one being read. Everything slow (card access, unpacking, page
// layout) runs on the service's own task, so every call here returns at once and the result
// arrives as an event.
namespace book_service {

inline constexpr const char* kBooksFolderName = "books";
inline constexpr int kTextSizeCount = book_text::kBookFontSizeCount;

// Titles in plain ASCII, ready for the interface fonts. Shared text because a string per title
// would come out of scarce internal RAM.
class TitleList {
public:
    void Add(std::string_view title)
    {
        ends_.push_back(static_cast<uint32_t>((text_ += title).size()));
    }
    int size() const { return static_cast<int>(ends_.size()); }
    std::string_view operator[](int index) const
    {
        const uint32_t begin = index > 0 ? ends_[static_cast<size_t>(index) - 1] : 0;
        return std::string_view(text_).substr(begin, ends_[static_cast<size_t>(index)] - begin);
    }
    bool operator==(const TitleList& other) const
    {
        return text_ == other.text_ && ends_ == other.ends_;
    }

private:
    std::string text_ = {};
    std::vector<uint32_t> ends_ = {};
};

enum class LibraryState : uint8_t { kLoading, kReady, kNoCard };

struct Library {
    LibraryState state = LibraryState::kLoading;
    TitleList titles = {};
    TitleList file_names = {};  // parallel to titles
};

// The page on screen. `chapters` and `content` never change once published.
struct Reading {
    std::shared_ptr<const book_text::PageContent> content = nullptr;
    std::shared_ptr<const TitleList> chapters = nullptr;
    int current_chapter = -1;
    int page = 0;  // from 0, within the current section of the book
    int page_count = 0;
    int percent = 0;
    int text_size = 0;
    uint32_t serial = 0;  // different for every page published; 0 when no book is open
};

enum class Event : uint8_t {
    kLibraryChanged,
    kBookOpened,
    kPageChanged,
    // The rest are failures. The page that was showing, if any, stays.
    kCardError,
    kBookDamaged,
    kBookCopyProtected,
    kBookHasNoText,
};

// Runs on the service's task and must not block.
using EventHandler = void (*)(Event event);

struct PageArea {
    int width = 0;
    int height = 0;
};

// Starts nothing: the task and its memory are only claimed when Books is first opened.
void Init(EventHandler handler, PageArea page_area);

esp_err_t RefreshLibrary();
std::shared_ptr<const Library> GetLibrary();

// Opens at the page last read.
esp_err_t OpenBook(std::string_view file_name);
void CloseBook();
void TurnPage(int delta);
void GoToChapter(int index);
void SetTextSize(int size_index);
Reading GetReading();

// Saves the reading position now instead of a few seconds after the last page turn.
void SaveSoon();

}  // namespace book_service

#endif  // BOOK_SERVICE_H_
