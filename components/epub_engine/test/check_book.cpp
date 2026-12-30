// Host check for the book engine: opens an EPUB, lays out every section at every text size, and
// verifies that the pages cover the text exactly once and stay inside the text area. Optionally
// draws pages with the same drawing code as the device.
//   check_book <file.epub> [out_prefix size_index section page_count]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "book_text/book_font.h"
#include "book_text/utf8.h"
#include "epaper_ui/reader_page.h"
#include "epub_engine/book.h"
#include "epub_engine/layout.h"
#include "epub_engine/reading_session.h"

namespace {

constexpr int kRawWidth = 800;
constexpr int kRawHeight = 480;

int s_failures = 0;

void Fail(const std::string& what)
{
    if (++s_failures <= 10) {
        std::printf("FAIL %s\n", what.c_str());
    }
}

int RunWidth(const book_text::PageContent& page, const book_text::PageRun& run)
{
    const book_text::BookFont& font = book_text::GetBookFont(run.size_index, run.style);
    int width = 0;
    const std::string_view text =
        std::string_view(page.text).substr(run.text_offset, run.text_length);
    for (size_t pos = 0; pos < text.size();) {
        width += book_text::FindBookGlyph(font, book_text::DecodeUtf8(text, &pos))->advance;
    }
    return width;
}

// The page's characters without spaces, soft hyphens or the hyphens added at line ends.
std::string Skeleton(std::string_view text)
{
    std::string out;
    for (size_t pos = 0; pos < text.size();) {
        const size_t at = pos;
        const uint32_t codepoint = book_text::DecodeUtf8(text, &pos);
        if (codepoint != ' ' && codepoint != '-' && codepoint != 0xAD) {
            out.append(text.substr(at, pos - at));
        }
    }
    return out;
}

void SavePage(const epaper_ui::ReaderPageState& state, const std::string& path)
{
    std::vector<uint8_t> frame(kRawWidth / 8 * kRawHeight, 0xFF);
    epaper_ui::DrawReaderPage(frame.data(), kRawWidth, kRawHeight, kRawHeight, kRawWidth, state);
    std::ofstream file(path, std::ios::binary);
    file << "P5\n" << kRawHeight << " " << kRawWidth << "\n255\n";
    for (int y = 0; y < kRawWidth; ++y) {
        for (int x = 0; x < kRawHeight; ++x) {
            const size_t index = static_cast<size_t>(kRawHeight - 1 - x) * (kRawWidth / 8) + y / 8;
            file.put((frame[index] & (0x80 >> (y & 7))) != 0 ? '\xFF' : '\0');
        }
    }
}

// Reads the book the way the device does: page by page to the end and back, then through every
// contents entry. `expected_pages` leaves out sections without words, which are skipped, so a book
// that ends in pictures stops short of 100%.
void CheckSession(const epub_engine::ReadAtFn& read_at, uint32_t size,
                  const epub_engine::PageStyle& style, size_t expected_pages, bool ends_in_words)
{
    epub_engine::ReadingSession session;
    if (session.Open(read_at, size, style, {}) != epub_engine::Status::kOk) {
        if (expected_pages > 0) {
            Fail("session: did not open");
        }
        return;
    }
    const auto walk = [&](int delta) {
        size_t pages = 0;
        epub_engine::Position before;
        do {
            before = session.position();
            ++pages;
            if (session.Turn(delta) != epub_engine::Status::kOk) {
                Fail("session: turn failed");
                return pages;
            }
        } while (session.position().section != before.section ||
                 session.position().offset != before.offset);
        return pages;
    };
    const size_t forward = walk(1);
    if (ends_in_words && session.percent() != 100) {
        Fail("session: last page is not 100%");
    }
    const size_t back = walk(-1);
    if (forward != expected_pages || back != expected_pages) {
        Fail("session: walked " + std::to_string(forward) + " and " + std::to_string(back) +
             " pages of " + std::to_string(expected_pages));
    }

    if (session.Turn(1000000) != epub_engine::Status::kOk ||
        (ends_in_words && session.percent() != 100)) {
        Fail("session: long jump did not stop at the end");
    }
    const epub_engine::Position end = session.position();
    epub_engine::ReadingSession reopened;
    if (reopened.Open(read_at, size, style, end) != epub_engine::Status::kOk ||
        reopened.position().section != end.section || reopened.position().offset != end.offset) {
        Fail("session: did not reopen at the same page");
    }

    for (size_t index = 0; index < session.book().contents().size(); ++index) {
        if (session.GoToContents(static_cast<int>(index)) != epub_engine::Status::kOk) {
            continue;  // Nothing but pictures from here on.
        }
        const epub_engine::Position at = session.position();
        for (int size_index = 0; size_index < book_text::kBookFontSizeCount; ++size_index) {
            session.SetSize(size_index);
            if (session.position().section != at.section ||
                session.position().offset > at.offset) {
                Fail("session: changing the text size skipped text");
            }
        }
        session.SetSize(style.size_index);
        (void)session.CurrentContents();
        (void)session.BuildCurrentPage();
    }
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        return 2;
    }
    std::ifstream file(argv[1], std::ios::binary | std::ios::ate);
    const uint32_t size = static_cast<uint32_t>(file.tellg());
    const auto read_at = [&file](uint32_t offset, void* out, size_t length) {
        file.clear();
        file.seekg(offset);
        file.read(static_cast<char*>(out), static_cast<std::streamsize>(length));
        return static_cast<size_t>(file.gcount()) == length;
    };

    epub_engine::Book book;
    const epub_engine::Status status = book.Open(read_at, size);
    std::string title;
    (void)epub_engine::Book::ReadTitle(read_at, size, &title);
    std::printf("%s: status=%d title='%s' sections=%d contents=%zu\n", argv[1],
                static_cast<int>(status), book_text::FoldToAscii(title).c_str(),
                book.section_count(), book.contents().size());
    if (status != epub_engine::Status::kOk) {
        return 3;
    }

    const epaper_ui::UiRect area = epaper_ui::ReaderTextArea(kRawHeight, kRawWidth);
    size_t pages[book_text::kBookFontSizeCount] = {};
    size_t text_bytes = 0;
    size_t readable_pages = 0;
    bool ends_in_words = false;
    size_t lost_anchors = 0;
    size_t missing_glyphs = 0;
    double slowest_ms = 0;
    int last_percent = 0;
    for (int section = 0; section < book.section_count(); ++section) {
        epub_engine::ChapterText chapter;
        const auto started = std::chrono::steady_clock::now();
        const epub_engine::Status loaded = book.LoadSection(section, &chapter);
        if (loaded != epub_engine::Status::kOk) {
            Fail("section " + std::to_string(section) + " status " +
                 std::to_string(static_cast<int>(loaded)));
            continue;
        }
        text_bytes += chapter.text.size();
        ends_in_words = chapter.has_words;
        for (const auto& entry : book.contents()) {
            uint32_t offset = 0;
            if (entry.section == section && entry.anchor_hash != 0 &&
                !chapter.FindAnchor(entry.anchor_hash, &offset)) {
                ++lost_anchors;
            }
        }
        const std::string expected = Skeleton(chapter.text.view());
        for (int size_index = 0; size_index < book_text::kBookFontSizeCount; ++size_index) {
            const epub_engine::PageStyle style = {area.width, area.height, size_index};
            const std::vector<uint32_t> starts = epub_engine::Paginate(chapter, style);
            if (size_index == 1) {
                slowest_ms = std::max(
                    slowest_ms, std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - started)
                                    .count());
            }
            pages[size_index] += starts.size();
            if (size_index == 1 && chapter.has_words) {
                readable_pages += starts.size();
            }
            std::string actual;
            for (size_t index = 0; index < starts.size(); ++index) {
                const std::string where = "section " + std::to_string(section) + " size " +
                                          std::to_string(size_index) + " page " +
                                          std::to_string(index);
                if (index > 0 && starts[index] <= starts[index - 1]) {
                    Fail(where + ": pages do not advance");
                }
                if (epub_engine::PageForOffset(starts, starts[index]) != static_cast<int>(index)) {
                    Fail(where + ": offset maps to another page");
                }
                const int percent = book.PercentAt(section, starts[index],
                                                   static_cast<uint32_t>(chapter.text.size()));
                if (size_index == 1) {
                    if (percent < last_percent || percent > 100) {
                        Fail(where + ": percentage goes backwards");
                    }
                    last_percent = percent;
                }
                const book_text::PageContent page =
                    epub_engine::BuildPage(chapter, style, starts[index]);
                actual += Skeleton(page.text);
                for (const book_text::PageRun& run : page.runs) {
                    if (run.x < 0 || run.x + RunWidth(page, run) > area.width) {
                        Fail(where + ": text runs past the margin");
                    }
                    const book_text::BookFont& font =
                        book_text::GetBookFont(run.size_index, run.style);
                    if (run.baseline + font.line_height - font.ascent > area.height + 1 ||
                        run.baseline < 0) {
                        Fail(where + ": text runs off the page");
                    }
                }
            }
            if (actual != expected) {
                Fail("section " + std::to_string(section) + " size " + std::to_string(size_index) +
                     ": page text differs from the chapter");
            }
        }
        const book_text::BookFont& font = book_text::GetBookFont(1, 0);
        const std::string_view text = chapter.text.view();
        for (size_t pos = 0; pos < text.size();) {
            const uint32_t codepoint = book_text::DecodeUtf8(text, &pos);
            if (codepoint != 0xAD &&
                book_text::FindBookGlyph(font, codepoint) == &font.glyphs[font.glyph_count - 1]) {
                ++missing_glyphs;
            }
        }
    }
    CheckSession(read_at, size, {area.width, area.height, 1}, readable_pages, ends_in_words);
    std::printf("  text=%zu bytes pages=%zu/%zu/%zu/%zu slowest section=%.1f ms "
                "missing characters=%zu contents links not found=%zu failures=%d\n",
                text_bytes, pages[0], pages[1], pages[2], pages[3], slowest_ms, missing_glyphs,
                lost_anchors, s_failures);

    if (argc >= 6) {
        const int size_index = std::atoi(argv[3]);
        const int section = std::atoi(argv[4]);
        epub_engine::ChapterText chapter;
        (void)book.LoadSection(section, &chapter);
        const epub_engine::PageStyle style = {area.width, area.height, size_index};
        const std::vector<uint32_t> starts = epub_engine::Paginate(chapter, style);
        for (int page = 0; page < std::min<int>(std::atoi(argv[5]), starts.size()); ++page) {
            epaper_ui::ReaderPageState state = {};
            state.content = std::make_shared<book_text::PageContent>(
                epub_engine::BuildPage(chapter, style, starts[page]));
            state.position_text =
                "Page " + std::to_string(page + 1) + " of " + std::to_string(starts.size());
            state.percent_text =
                std::to_string(book.PercentAt(section, starts[page],
                                              static_cast<uint32_t>(chapter.text.size()))) +
                "%";
            SavePage(state, std::string(argv[2]) + std::to_string(page) + ".pgm");
        }
    }
    return s_failures == 0 ? 0 : 1;
}
