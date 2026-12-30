#include "epub_engine/reading_session.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace epub_engine {

Status ReadingSession::Open(ReadAtFn read_at, uint32_t file_size, const PageStyle& style,
                            Position start)
{
    style_ = style;
    Status status = book_.Open(std::move(read_at), file_size);
    if (status != Status::kOk) {
        return status;
    }
    const int wanted = std::clamp(start.section, 0, std::max(0, book_.section_count() - 1));
    int section = 0;
    ChapterText chapter;
    status = FindReadable(wanted, 1, &section, &chapter);
    if (status == Status::kNotFound) {
        status = FindReadable(wanted - 1, -1, &section, &chapter);
    }
    if (status != Status::kOk) {
        return status;
    }
    Enter(section, std::move(chapter));
    page_ = section == start.section ? PageForOffset(page_starts_, start.offset) : 0;
    return Status::kOk;
}

Status ReadingSession::Turn(int delta)
{
    while (delta != 0) {
        const int target = page_ + delta;
        if (target >= 0 && target < page_count()) {
            page_ = target;
            return Status::kOk;
        }
        const int direction = delta > 0 ? 1 : -1;
        int section = 0;
        ChapterText chapter;
        const Status status = FindReadable(section_ + direction, direction, &section, &chapter);
        if (status == Status::kNotFound) {
            page_ = delta > 0 ? page_count() - 1 : 0;
            return Status::kOk;
        }
        if (status != Status::kOk) {
            return status;
        }
        // Pages used up reaching the neighbouring section's nearest page.
        delta -= delta > 0 ? page_count() - page_ : -(page_ + 1);
        Enter(section, std::move(chapter));
        page_ = direction > 0 ? 0 : page_count() - 1;
    }
    return Status::kOk;
}

Status ReadingSession::GoToContents(int index)
{
    if (index < 0 || index >= static_cast<int>(book_.contents().size())) {
        return Status::kNotFound;
    }
    const Book::ContentsEntry& entry = book_.contents()[static_cast<size_t>(index)];
    if (entry.section != section_) {
        int section = 0;
        ChapterText chapter;
        const Status status = FindReadable(entry.section, 1, &section, &chapter);
        if (status != Status::kOk) {
            return status;
        }
        Enter(section, std::move(chapter));
    }
    uint32_t offset = 0;
    if (entry.section == section_ && entry.anchor_hash != 0) {
        (void)chapter_.FindAnchor(entry.anchor_hash, &offset);
    }
    page_ = PageForOffset(page_starts_, offset);
    return Status::kOk;
}

void ReadingSession::SetSize(int size_index)
{
    const uint32_t offset = page_starts_[page_];
    style_.size_index = size_index;
    page_starts_ = Paginate(chapter_, style_);
    page_ = PageForOffset(page_starts_, offset);
}

book_text::PageContent ReadingSession::BuildCurrentPage() const
{
    return BuildPage(chapter_, style_, page_starts_[page_]);
}

int ReadingSession::percent() const
{
    if (section_ == book_.section_count() - 1 && page_ == page_count() - 1) {
        return 100;
    }
    return book_.PercentAt(section_, page_starts_[page_],
                           static_cast<uint32_t>(chapter_.text.size()));
}

int ReadingSession::CurrentContents() const
{
    const uint32_t page_end = page_ + 1 < page_count()
                                  ? page_starts_[page_ + 1]
                                  : static_cast<uint32_t>(chapter_.text.size()) + 1;
    int current = -1;
    const std::vector<Book::ContentsEntry>& contents = book_.contents();
    for (size_t index = 0; index < contents.size(); ++index) {
        const Book::ContentsEntry& entry = contents[index];
        uint32_t offset = 0;
        if (entry.section > section_ ||
            (entry.section == section_ && entry.anchor_hash != 0 &&
             chapter_.FindAnchor(entry.anchor_hash, &offset) && offset >= page_end)) {
            continue;
        }
        current = static_cast<int>(index);
    }
    return current;
}

Status ReadingSession::LoadReadable(int section, ChapterText* out) const
{
    Status status = book_.LoadSection(section, out);
    if (status == Status::kOk || status == Status::kIoError) {
        return status;
    }
    // One bad section should not end the book, so it reads as a one-line page.
    constexpr std::string_view kUnreadable =
        "<html><body><p><i>This part of the book can't be shown.</i></p></body></html>";
    *out = {};
    return ParseChapter(kUnreadable, {}, out) ? Status::kOk : Status::kTooLarge;
}

Status ReadingSession::FindReadable(int section, int direction, int* found, ChapterText* out) const
{
    for (; section >= 0 && section < book_.section_count(); section += direction) {
        const Status status = LoadReadable(section, out);
        if (status != Status::kOk) {
            return status;
        }
        if (out->has_words) {
            *found = section;
            return Status::kOk;
        }
    }
    return Status::kNotFound;
}

void ReadingSession::Enter(int section, ChapterText chapter)
{
    section_ = section;
    chapter_ = std::move(chapter);
    page_starts_ = Paginate(chapter_, style_);
    page_ = 0;
}

}  // namespace epub_engine
