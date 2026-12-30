#ifndef EPUB_ENGINE_CHAPTER_H_
#define EPUB_ENGINE_CHAPTER_H_

#include <cstdint>
#include <string_view>
#include <vector>

#include "epub_engine/buffer.h"

namespace epub_engine {

enum class BlockKind : uint8_t { kBody, kHeading1, kHeading2, kHeading3, kPreformatted, kRule };

// A paragraph, heading, list item or similar: a stretch of ChapterText::text.
struct Block {
    uint32_t begin = 0;
    uint32_t end = 0;
    BlockKind kind = BlockKind::kBody;
    uint8_t indent = 0;
    bool centered = false;
    // Follows a line break inside the same paragraph, so no space goes above it.
    bool continuation = false;
};

// The style applies from `offset` until the next run.
struct StyleRun {
    uint32_t offset = 0;
    uint8_t style = 0;  // book_text::kStyle* bits
};

struct Anchor {
    uint32_t id_hash = 0;
    uint32_t offset = 0;
};

// One content file of a book, reduced to styled text.
struct ChapterText {
    Buffer text = {};  // UTF-8, whitespace collapsed
    std::vector<Block> blocks = {};
    std::vector<StyleRun> styles = {};
    std::vector<Anchor> anchors = {};
    // False for cover and other picture-only pages, which are worth skipping.
    bool has_words = false;

    bool FindAnchor(uint32_t id_hash, uint32_t* offset) const;
};

// The few CSS properties the reader honours, for one class name.
struct ClassStyle {
    uint32_t name_hash = 0;
    int8_t bold = -1;  // -1 when the class does not say
    int8_t italic = -1;
    int8_t centered = -1;
};

// Adds the class rules of one style sheet. Later rules win.
void ParseStyleSheet(std::string_view css, std::vector<ClassStyle>* classes);

// False only when memory runs out.
bool ParseChapter(std::string_view html, const std::vector<ClassStyle>& classes, ChapterText* out);

}  // namespace epub_engine

#endif  // EPUB_ENGINE_CHAPTER_H_
