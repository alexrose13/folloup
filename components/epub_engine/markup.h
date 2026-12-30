#ifndef EPUB_ENGINE_MARKUP_H_
#define EPUB_ENGINE_MARKUP_H_

#include <cstdint>
#include <string>
#include <string_view>

namespace epub_engine {

uint32_t HashText(std::string_view text);
bool EqualsIgnoreCase(std::string_view left, std::string_view right);
// Appends `raw` with &entities; resolved. Unknown entities are kept as written.
void AppendDecoded(std::string_view raw, std::string* out);
// Reads the entity starting at raw[*pos] == '&'. On success advances past it.
bool DecodeEntity(std::string_view raw, size_t* pos, uint32_t* codepoint);

// Forgiving pull parser for the XML and XHTML inside an EPUB. Views point into the source.
class MarkupReader {
public:
    enum class Token : uint8_t { kEnd, kText, kOpen, kClose };

    explicit MarkupReader(std::string_view source) : source_(source) {}

    Token Next();
    // Undecoded text for kText.
    std::string_view text() const { return text_; }
    // True for CDATA, whose text has no entities.
    bool is_literal() const { return is_literal_; }
    // Tag name without its namespace prefix.
    std::string_view name() const { return name_; }
    bool Is(std::string_view name) const { return EqualsIgnoreCase(name_, name); }
    bool self_closing() const { return self_closing_; }
    // Raw attribute value, matched without namespace prefix; empty when absent.
    std::string_view Attribute(std::string_view name) const;
    std::string DecodedAttribute(std::string_view name) const;

private:
    std::string_view source_;
    size_t pos_ = 0;
    std::string_view text_ = {};
    std::string_view name_ = {};
    std::string_view attributes_ = {};
    bool self_closing_ = false;
    bool is_literal_ = false;
};

}  // namespace epub_engine

#endif  // EPUB_ENGINE_MARKUP_H_
