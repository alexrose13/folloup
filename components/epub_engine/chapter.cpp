#include "epub_engine/chapter.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "book_text/book_font.h"
#include "book_text/utf8.h"
#include "markup.h"

namespace epub_engine {
namespace {

using book_text::kStyleBold;
using book_text::kStyleItalic;
using book_text::kStyleSuperscript;

// Bounds what a malformed or hostile file can make us allocate. Past these the text still
// loads, just with less structure.
constexpr size_t kMaxBlocks = 40000;
constexpr size_t kMaxStyleRuns = 40000;
constexpr size_t kMaxAnchors = 20000;
constexpr size_t kMaxDepth = 256;
constexpr size_t kMaxClasses = 2000;
constexpr uint8_t kMaxIndent = 4;

bool IsAsciiSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && IsAsciiSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && IsAsciiSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool StartsWith(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() &&
           EqualsIgnoreCase(text.substr(0, prefix.size()), prefix);
}

// Reads "name: value; name: value".
void ApplyDeclarations(std::string_view declarations, ClassStyle* style)
{
    while (!declarations.empty()) {
        const size_t end = std::min(declarations.find(';'), declarations.size());
        const std::string_view declaration = declarations.substr(0, end);
        declarations.remove_prefix(std::min(end + 1, declarations.size()));
        const size_t colon = declaration.find(':');
        if (colon == std::string_view::npos) {
            continue;
        }
        const std::string_view name = Trim(declaration.substr(0, colon));
        const std::string_view value = Trim(declaration.substr(colon + 1));
        if (EqualsIgnoreCase(name, "font-style")) {
            if (StartsWith(value, "italic") || StartsWith(value, "oblique")) {
                style->italic = 1;
            } else if (StartsWith(value, "normal")) {
                style->italic = 0;
            }
        } else if (EqualsIgnoreCase(name, "font-weight")) {
            if (StartsWith(value, "bold")) {
                style->bold = 1;
            } else if (StartsWith(value, "normal")) {
                style->bold = 0;
            } else if (value.size() >= 3 && value[0] >= '1' && value[0] <= '9') {
                style->bold = value[0] >= '6' ? 1 : 0;
            }
        } else if (EqualsIgnoreCase(name, "text-align")) {
            style->centered = StartsWith(value, "center") ? 1 : 0;
        }
    }
}

void MergeStyle(const ClassStyle& from, ClassStyle* into)
{
    into->bold = from.bold >= 0 ? from.bold : into->bold;
    into->italic = from.italic >= 0 ? from.italic : into->italic;
    into->centered = from.centered >= 0 ? from.centered : into->centered;
}

struct Element {
    uint32_t name_hash = 0;
    uint8_t style = 0;
    uint8_t indent = 0;
    BlockKind kind = BlockKind::kBody;
    bool centered = false;
    bool is_block = false;
    bool is_cell = false;
    // Lists: next number for <ol>, 0 for <ul>, -1 for anything else.
    int32_t next_number = -1;
};

uint32_t HashLower(std::string_view name)
{
    char lower[16];
    const size_t size = std::min(name.size(), sizeof(lower));
    for (size_t index = 0; index < size; ++index) {
        const char c = name[index];
        lower[index] = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    }
    return HashText({lower, size});
}

bool IsOneOf(std::string_view name, std::initializer_list<std::string_view> names)
{
    return std::any_of(names.begin(), names.end(),
                       [name](std::string_view other) { return EqualsIgnoreCase(name, other); });
}

bool IsVoidTag(std::string_view name)
{
    return IsOneOf(name, {"br", "hr", "img", "image", "meta", "link", "input", "col", "wbr",
                          "source", "area", "base", "param", "track", "embed"});
}

bool IsBlockTag(std::string_view name)
{
    return IsOneOf(name, {"p", "div", "li", "blockquote", "pre", "h1", "h2", "h3", "h4", "h5",
                          "h6", "ul", "ol", "dl", "dt", "dd", "table", "tr", "caption", "section",
                          "article", "aside", "header", "footer", "nav", "figure", "figcaption",
                          "body", "address", "main", "center", "hgroup", "details", "summary"});
}

class ChapterBuilder {
public:
    ChapterBuilder(const std::vector<ClassStyle>& classes, ChapterText* out)
        : classes_(classes), out_(out)
    {
    }

    bool Build(std::string_view html)
    {
        // The text never outgrows its markup by more than a few list numbers; Append() stops
        // at the end of the buffer in any case.
        if (!out_->text.Allocate(html.size() + 1024)) {
            return false;
        }
        stack_.push_back({});
        MarkupReader reader(html);
        uint32_t skipping = 0;  // hash of the element whose contents are being dropped
        int skip_depth = 0;
        for (MarkupReader::Token token = reader.Next(); token != MarkupReader::Token::kEnd;
             token = reader.Next()) {
            if (skipping != 0) {
                if (token == MarkupReader::Token::kText || HashLower(reader.name()) != skipping) {
                    continue;
                }
                if (token == MarkupReader::Token::kOpen) {
                    skip_depth += reader.self_closing() ? 0 : 1;
                } else if (--skip_depth == 0) {
                    skipping = 0;
                }
                continue;
            }
            switch (token) {
                case MarkupReader::Token::kText:
                    AddText(reader.text(), reader.is_literal());
                    break;
                case MarkupReader::Token::kOpen:
                    if (IsOneOf(reader.name(), {"head", "script", "style", "title", "template",
                                                "rp", "rt"})) {
                        if (!reader.self_closing()) {
                            skipping = HashLower(reader.name());
                            skip_depth = 1;
                        }
                        break;
                    }
                    Open(reader);
                    break;
                case MarkupReader::Token::kClose:
                    Close(reader.name());
                    break;
                case MarkupReader::Token::kEnd:
                    break;
            }
        }
        EndBlock();
        out_->text.Shrink(size_);
        out_->blocks.shrink_to_fit();
        out_->styles.shrink_to_fit();
        out_->anchors.shrink_to_fit();
        return true;
    }

private:
    void Append(const char* data, size_t size)
    {
        if (size > out_->text.size() - size_) {
            return;
        }
        std::memcpy(out_->text.data() + size_, data, size);
        size_ += size;
    }

    void SetStyle(uint8_t style)
    {
        if (style == current_style_ || out_->styles.size() >= kMaxStyleRuns) {
            return;
        }
        current_style_ = style;
        if (!out_->styles.empty() && out_->styles.back().offset == size_) {
            out_->styles.back().style = style;
            return;
        }
        out_->styles.push_back({static_cast<uint32_t>(size_), style});
    }

    // Starts a block if none is open, then writes any space owed before the next character.
    void PrepareForText()
    {
        if (!block_open_) {
            if (out_->blocks.size() >= kMaxBlocks) {
                // Out of blocks: keep adding to the last one.
                size_t last = out_->blocks.size() - 1;
                out_->blocks[last].end = static_cast<uint32_t>(size_);
                Append(" ", 1);
            } else {
                const Element& top = stack_.back();
                Block block = {};
                block.begin = static_cast<uint32_t>(size_);
                block.kind = top.kind;
                block.indent = top.indent;
                block.centered = top.centered;
                block.continuation = next_is_continuation_;
                out_->blocks.push_back(block);
            }
            block_open_ = true;
            pending_space_ = false;
            if (!pending_marker_.empty()) {
                SetStyle(0);
                Append(pending_marker_.data(), pending_marker_.size());
                pending_marker_.clear();
            }
        }
        next_is_continuation_ = false;
        if (pending_space_) {
            Append(" ", 1);
            pending_space_ = false;
        }
        SetStyle(stack_.back().style);
    }

    void EndBlock()
    {
        if (block_open_) {
            out_->blocks.back().end = static_cast<uint32_t>(size_);
        }
        block_open_ = false;
        pending_space_ = false;
        next_is_continuation_ = false;
    }

    void BreakLine()
    {
        const bool had_text = block_open_;
        EndBlock();
        next_is_continuation_ = had_text;
    }

    void AddText(std::string_view raw, bool literal)
    {
        const bool preformatted = stack_.back().kind == BlockKind::kPreformatted;
        size_t pos = 0;
        while (pos < raw.size()) {
            const char c = raw[pos];
            if (IsAsciiSpace(c)) {
                ++pos;
                if (!preformatted) {
                    pending_space_ = block_open_;
                } else if (c == '\n') {
                    BreakLine();
                } else if (c != '\r') {
                    PrepareForText();
                    Append(" ", 1);
                }
                continue;
            }
            uint32_t codepoint = 0;
            if (c == '&' && !literal && DecodeEntity(raw, &pos, &codepoint)) {
                if (codepoint <= 0x20) {
                    pending_space_ = block_open_;
                    continue;
                }
                char encoded[4];
                const size_t length = book_text::EncodeUtf8(codepoint, encoded);
                PrepareForText();
                Append(encoded, length);
                out_->has_words = out_->has_words || codepoint > 0xA0;
                continue;
            }
            // Copy the plain stretch up to the next space or entity in one go.
            size_t end = pos + 1;
            while (end < raw.size() && raw[end] != '&' && !IsAsciiSpace(raw[end])) {
                ++end;
            }
            PrepareForText();
            Append(raw.data() + pos, end - pos);
            out_->has_words = true;
            pos = end;
        }
    }

    void AddImage(const MarkupReader& reader)
    {
        const std::string alt = reader.DecodedAttribute("alt");
        const std::string_view label = Trim(alt);
        PrepareForText();
        if (!label.empty() && label.size() <= 2) {
            // A decorated initial: its description is the letter it stands for.
            Append(label.data(), label.size());
            return;
        }
        const uint8_t style = current_style_;
        SetStyle(kStyleItalic);
        Append("[Image", 6);
        if (!label.empty()) {
            Append(": ", 2);
            Append(label.data(), label.size());
        }
        Append("]", 1);
        SetStyle(style);
    }

    void ApplyClasses(const MarkupReader& reader, ClassStyle* style) const
    {
        std::string_view names = reader.Attribute("class");
        while (!names.empty()) {
            names = Trim(names);
            size_t end = 0;
            while (end < names.size() && !IsAsciiSpace(names[end])) {
                ++end;
            }
            if (end == 0) {
                break;
            }
            const uint32_t hash = HashText(names.substr(0, end));
            const auto found = std::find_if(
                classes_.begin(), classes_.end(),
                [hash](const ClassStyle& candidate) { return candidate.name_hash == hash; });
            if (found != classes_.end()) {
                MergeStyle(*found, style);
            }
            names.remove_prefix(end);
        }
        const std::string_view inline_style = reader.Attribute("style");
        if (!inline_style.empty()) {
            ApplyDeclarations(inline_style, style);
        }
    }

    void Open(const MarkupReader& reader)
    {
        const std::string_view name = reader.name();
        const bool is_block = IsBlockTag(name);
        if (is_block) {
            // An unclosed <p> ends where the next block starts.
            if (reader.Is("p") && stack_.back().name_hash == HashText("p")) {
                stack_.pop_back();
            }
            EndBlock();
        }

        std::string_view id = reader.Attribute("id");
        if (id.empty() && reader.Is("a")) {
            id = reader.Attribute("name");
        }
        if (!id.empty() && out_->anchors.size() < kMaxAnchors) {
            out_->anchors.push_back({HashText(id), static_cast<uint32_t>(size_)});
        }

        if (IsVoidTag(name)) {
            if (reader.Is("br")) {
                BreakLine();
            } else if (reader.Is("hr")) {
                EndBlock();
                PrepareForText();
                SetStyle(0);
                Append("* * *", 5);
                out_->blocks.back().kind = BlockKind::kRule;
                out_->blocks.back().centered = true;
                EndBlock();
            } else if (reader.Is("img") || reader.Is("image")) {
                AddImage(reader);
            }
            return;
        }

        Element element = stack_.back();
        element.name_hash = HashLower(name);
        element.is_block = is_block;
        element.is_cell = false;
        element.next_number = -1;

        ClassStyle css = {};
        if (IsOneOf(name, {"b", "strong", "th", "dt"})) {
            css.bold = 1;
        } else if (IsOneOf(name, {"i", "em", "cite", "dfn", "var"})) {
            css.italic = 1;
        } else if (reader.Is("center")) {
            css.centered = 1;
        } else if (reader.Is("sup")) {
            element.style |= kStyleSuperscript;
        } else if (reader.Is("pre")) {
            element.kind = BlockKind::kPreformatted;
        } else if (reader.Is("h1") || reader.Is("h2")) {
            element.kind = reader.Is("h1") ? BlockKind::kHeading1 : BlockKind::kHeading2;
            css.bold = 1;
        } else if (IsOneOf(name, {"h3", "h4", "h5", "h6"})) {
            element.kind = BlockKind::kHeading3;
            css.bold = 1;
        } else if (IsOneOf(name, {"blockquote", "dd"})) {
            element.indent = std::min<uint8_t>(element.indent + 1, kMaxIndent);
        } else if (reader.Is("ul") || reader.Is("ol")) {
            element.indent = std::min<uint8_t>(element.indent + 1, kMaxIndent);
            element.next_number = 0;
            if (reader.Is("ol")) {
                const std::string start(reader.Attribute("start").substr(0, 9));
                element.next_number = start.empty() ? 1 : std::max(1, std::atoi(start.c_str()));
            }
        } else if (reader.Is("li")) {
            Element& list = stack_.back();
            if (list.next_number > 0) {
                pending_marker_ = std::to_string(list.next_number++) + ". ";
            } else if (list.next_number == 0) {
                pending_marker_ = "\xE2\x80\xA2 ";
            }
        } else if (reader.Is("tr")) {
            row_has_cell_ = false;
        }
        if (reader.Is("td") || reader.Is("th")) {
            element.is_cell = true;
            if (row_has_cell_ && block_open_) {
                pending_space_ = false;
                Append(" |", 2);
                pending_space_ = true;
            }
            row_has_cell_ = true;
        }

        ApplyClasses(reader, &css);
        if (css.bold >= 0) {
            element.style = static_cast<uint8_t>((element.style & ~kStyleBold) |
                                                 (css.bold != 0 ? kStyleBold : 0));
        }
        if (css.italic >= 0) {
            element.style = static_cast<uint8_t>((element.style & ~kStyleItalic) |
                                                 (css.italic != 0 ? kStyleItalic : 0));
        }
        if (css.centered >= 0 && is_block) {
            element.centered = css.centered != 0;
        }

        if (reader.self_closing()) {
            if (is_block) {
                EndBlock();
            }
            return;
        }
        if (stack_.size() < kMaxDepth) {
            stack_.push_back(element);
        }
    }

    void Close(std::string_view name)
    {
        const uint32_t hash = HashLower(name);
        for (size_t index = stack_.size(); index-- > 1;) {
            if (stack_[index].name_hash != hash) {
                continue;
            }
            bool ends_block = false;
            for (size_t inner = index; inner < stack_.size(); ++inner) {
                ends_block = ends_block || stack_[inner].is_block;
            }
            stack_.resize(index);
            if (ends_block) {
                EndBlock();
                pending_marker_.clear();
            }
            return;
        }
    }

    const std::vector<ClassStyle>& classes_;
    ChapterText* out_;
    std::vector<Element> stack_ = {};
    std::string pending_marker_ = {};
    size_t size_ = 0;
    uint8_t current_style_ = 0;
    bool block_open_ = false;
    bool pending_space_ = false;
    bool next_is_continuation_ = false;
    bool row_has_cell_ = false;
};

// Handles one selector list, e.g. "p.quote, .note". Only the last part of each selector counts,
// and only when it names a class.
void AddRule(std::string_view selectors, const ClassStyle& style, std::vector<ClassStyle>* classes)
{
    while (!selectors.empty()) {
        const size_t end = std::min(selectors.find(','), selectors.size());
        std::string_view selector = Trim(selectors.substr(0, end));
        selectors.remove_prefix(std::min(end + 1, selectors.size()));
        const size_t last = selector.find_last_of(" \t\r\n>+~");
        if (last != std::string_view::npos) {
            selector.remove_prefix(last + 1);
        }
        const size_t dot = selector.rfind('.');
        if (dot == std::string_view::npos || selector.find_first_of(":[#") != std::string_view::npos) {
            continue;
        }
        const uint32_t hash = HashText(selector.substr(dot + 1));
        const auto found =
            std::find_if(classes->begin(), classes->end(),
                         [hash](const ClassStyle& item) { return item.name_hash == hash; });
        if (found != classes->end()) {
            MergeStyle(style, &*found);
        } else if (classes->size() < kMaxClasses) {
            classes->push_back(style);
            classes->back().name_hash = hash;
        }
    }
}

}  // namespace

bool ChapterText::FindAnchor(uint32_t id_hash, uint32_t* offset) const
{
    for (const Anchor& anchor : anchors) {
        if (anchor.id_hash == id_hash) {
            *offset = anchor.offset;
            return true;
        }
    }
    return false;
}

void ParseStyleSheet(std::string_view css, std::vector<ClassStyle>* classes)
{
    std::string selectors;
    size_t pos = 0;
    const auto skip_comment = [&css, &pos]() {
        if (css.substr(pos, 2) != "/*") {
            return false;
        }
        const size_t end = css.find("*/", pos + 2);
        pos = end == std::string_view::npos ? css.size() : end + 2;
        return true;
    };
    while (pos < css.size()) {
        if (skip_comment()) {
            continue;
        }
        const char c = css[pos];
        if (c == ';' || c == '}') {
            selectors.clear();  // end of an @import or a stray brace
            ++pos;
            continue;
        }
        if (c != '{') {
            selectors += c;
            ++pos;
            continue;
        }
        const size_t body = ++pos;
        const std::string_view trimmed = Trim(selectors);
        if (!trimmed.empty() && trimmed.front() == '@') {
            // @media, @font-face and the like do not apply here.
            int depth = 1;
            while (pos < css.size() && depth > 0) {
                depth += css[pos] == '{' ? 1 : css[pos] == '}' ? -1 : 0;
                ++pos;
            }
        } else {
            const size_t end = std::min(css.find('}', pos), css.size());
            ClassStyle style = {};
            ApplyDeclarations(css.substr(body, end - body), &style);
            if (style.bold >= 0 || style.italic >= 0 || style.centered >= 0) {
                AddRule(trimmed, style, classes);
            }
            pos = std::min(end + 1, css.size());
        }
        selectors.clear();
    }
}

bool ParseChapter(std::string_view html, const std::vector<ClassStyle>& classes, ChapterText* out)
{
    *out = {};
    return ChapterBuilder(classes, out).Build(html);
}

}  // namespace epub_engine
