#ifndef EPUB_ENGINE_BOOK_H_
#define EPUB_ENGINE_BOOK_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "epub_engine/chapter.h"
#include "epub_engine/status.h"
#include "epub_engine/zip_archive.h"

namespace epub_engine {

// An open EPUB: its reading order, contents list and the styles its chapters use. Names are packed
// into shared strings because small allocations come out of the device's scarce internal RAM.
class Book {
public:
    struct ContentsEntry {
        uint32_t title_offset = 0;
        uint16_t title_length = 0;
        uint16_t section = 0;
        uint32_t anchor_hash = 0;  // 0 for the start of the section
        uint8_t depth = 0;
    };

    // Reads only what the book list needs.
    static Status ReadTitle(ReadAtFn read_at, uint32_t file_size, std::string* title);

    Status Open(ReadAtFn read_at, uint32_t file_size);
    const std::string& title() const { return title_; }

    // Sections are the content files in reading order.
    int section_count() const { return static_cast<int>(sections_.size()); }
    Status LoadSection(int section, ChapterText* out) const;
    // Position in the whole book, 0 to 100, from a position inside one section.
    int PercentAt(int section, uint32_t offset, uint32_t section_length) const;

    const std::vector<ContentsEntry>& contents() const { return contents_; }
    std::string_view ContentsTitle(const ContentsEntry& entry) const
    {
        return std::string_view(contents_text_).substr(entry.title_offset, entry.title_length);
    }

private:
    struct Section {
        uint32_t path_offset = 0;
        uint16_t path_length = 0;
        uint32_t size = 0;
        uint64_t size_before = 0;
    };

    std::string_view SectionPath(const Section& section) const
    {
        return std::string_view(section_paths_).substr(section.path_offset, section.path_length);
    }
    Status CheckCopyProtection() const;
    void LoadContents(std::string_view path, bool is_ncx);
    void AddContentsEntry(std::string_view base, std::string_view href, std::string_view title,
                          int depth);

    ZipArchive archive_ = {};
    std::string title_ = {};
    std::string section_paths_ = {};
    std::vector<Section> sections_ = {};
    uint64_t total_size_ = 0;
    std::string contents_text_ = {};
    std::vector<ContentsEntry> contents_ = {};
    std::vector<ClassStyle> classes_ = {};
};

}  // namespace epub_engine

#endif  // EPUB_ENGINE_BOOK_H_
