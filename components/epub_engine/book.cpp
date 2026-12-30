#include "epub_engine/book.h"

#include <algorithm>

#include "markup.h"

namespace epub_engine {
namespace {

constexpr size_t kMaxPackageSize = 1024 * 1024;
constexpr size_t kMaxStyleSheetSize = 256 * 1024;
constexpr size_t kMaxStyleSheets = 8;
// One content file. Unpacked markup and text are both in PSRAM while it is being read.
constexpr size_t kMaxSectionSize = 2 * 1024 * 1024;
constexpr size_t kMaxSections = 3000;
constexpr size_t kMaxContentsEntries = 1000;
constexpr size_t kMaxTitleLength = 200;

int HexDigit(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

std::string PercentDecode(std::string_view text)
{
    std::string out;
    for (size_t pos = 0; pos < text.size(); ++pos) {
        if (text[pos] == '%' && pos + 2 < text.size() && HexDigit(text[pos + 1]) >= 0 &&
            HexDigit(text[pos + 2]) >= 0) {
            out += static_cast<char>((HexDigit(text[pos + 1]) << 4) | HexDigit(text[pos + 2]));
            pos += 2;
        } else {
            out += text[pos];
        }
    }
    return out;
}

// Resolves an href found in the file `base` to a path inside the archive, without its fragment.
std::string ResolvePath(std::string_view base, std::string_view href)
{
    std::string decoded_href;
    AppendDecoded(href.substr(0, href.find('#')), &decoded_href);
    const std::string relative = PercentDecode(decoded_href);
    std::string joined;
    if (relative.empty()) {
        return std::string(base);
    }
    if (relative.front() != '/') {
        const size_t slash = base.rfind('/');
        joined = slash == std::string_view::npos ? "" : std::string(base.substr(0, slash + 1));
    }
    joined += relative;

    std::string out;
    size_t pos = 0;
    while (pos <= joined.size()) {
        const size_t end = std::min(joined.find('/', pos), joined.size());
        const std::string part = joined.substr(pos, end - pos);
        if (part == "..") {
            const size_t slash = out.rfind('/');
            out.resize(slash == std::string::npos ? 0 : slash);
        } else if (!part.empty() && part != ".") {
            out += out.empty() ? "" : "/";
            out += part;
        }
        pos = end + 1;
    }
    return out;
}

uint32_t FragmentHash(std::string_view href)
{
    const size_t hash = href.find('#');
    if (hash == std::string_view::npos || hash + 1 >= href.size()) {
        return 0;
    }
    std::string decoded;
    AppendDecoded(href.substr(hash + 1), &decoded);
    return HashText(PercentDecode(decoded));
}

// Decodes and tidies text for a title: single spaces, no line breaks, bounded length.
void AppendCollapsed(std::string_view raw, bool literal, std::string* out)
{
    std::string decoded;
    if (literal) {
        decoded = raw;
    } else {
        AppendDecoded(raw, &decoded);
    }
    for (const char c : decoded) {
        const bool space = c == ' ' || c == '\t' || c == '\r' || c == '\n';
        if (space && (out->empty() || out->back() == ' ')) {
            continue;
        }
        if (out->size() >= kMaxTitleLength) {
            // Stop between characters, not inside one.
            if ((static_cast<uint8_t>(c) & 0xC0) != 0x80) {
                return;
            }
        }
        *out += space ? ' ' : c;
    }
}

void TrimEnd(std::string* text)
{
    while (!text->empty() && text->back() == ' ') {
        text->pop_back();
    }
}

Status FindPackage(const ZipArchive& archive, std::string* path)
{
    Buffer container;
    const Status status =
        archive.Extract("META-INF/container.xml", kMaxPackageSize, &container);
    if (status != Status::kOk) {
        return status == Status::kNotFound ? Status::kDamaged : status;
    }
    MarkupReader reader(container.view());
    for (auto token = reader.Next(); token != MarkupReader::Token::kEnd; token = reader.Next()) {
        if (token == MarkupReader::Token::kOpen && reader.Is("rootfile")) {
            *path = ResolvePath("", reader.Attribute("full-path"));
            return path->empty() ? Status::kDamaged : Status::kOk;
        }
    }
    return Status::kDamaged;
}

std::string ReadPackageTitle(std::string_view package)
{
    MarkupReader reader(package);
    std::string title;
    bool in_title = false;
    for (auto token = reader.Next(); token != MarkupReader::Token::kEnd; token = reader.Next()) {
        if (token == MarkupReader::Token::kText) {
            if (in_title) {
                AppendCollapsed(reader.text(), reader.is_literal(), &title);
            }
        } else if (reader.Is("title")) {
            if (token == MarkupReader::Token::kClose && !title.empty()) {
                break;
            }
            in_title = token == MarkupReader::Token::kOpen && !reader.self_closing();
        } else if (token == MarkupReader::Token::kClose && reader.Is("metadata")) {
            break;
        }
    }
    TrimEnd(&title);
    return title;
}

bool HasWord(std::string_view list, std::string_view word)
{
    size_t pos = 0;
    while (pos < list.size()) {
        const size_t end = std::min(list.find(' ', pos), list.size());
        if (EqualsIgnoreCase(list.substr(pos, end - pos), word)) {
            return true;
        }
        pos = end + 1;
    }
    return false;
}

}  // namespace

Status Book::ReadTitle(ReadAtFn read_at, uint32_t file_size, std::string* title)
{
    ZipArchive archive;
    Status status = archive.Open(std::move(read_at), file_size);
    std::string package_path;
    if (status == Status::kOk) {
        status = FindPackage(archive, &package_path);
    }
    Buffer package;
    if (status == Status::kOk) {
        status = archive.Extract(package_path, kMaxPackageSize, &package);
    }
    if (status == Status::kOk) {
        *title = ReadPackageTitle(package.view());
    }
    return status;
}

Status Book::CheckCopyProtection() const
{
    ZipEntry entry = {};
    if (archive_.Find("META-INF/rights.xml", &entry) || archive_.Find("META-INF/license.lcpl", &entry)) {
        return Status::kCopyProtected;
    }
    Buffer encryption;
    const Status status =
        archive_.Extract("META-INF/encryption.xml", kMaxPackageSize, &encryption);
    if (status == Status::kNotFound) {
        return Status::kOk;
    }
    if (status != Status::kOk) {
        return status;
    }
    // Scrambled fonts are harmless and appear in books without copy protection.
    MarkupReader reader(encryption.view());
    for (auto token = reader.Next(); token != MarkupReader::Token::kEnd; token = reader.Next()) {
        if (token != MarkupReader::Token::kOpen || !reader.Is("EncryptionMethod")) {
            continue;
        }
        const std::string_view algorithm = reader.Attribute("Algorithm");
        if (algorithm != "http://www.idpf.org/2008/embedding" &&
            algorithm != "http://ns.adobe.com/pdf/enc#RC") {
            return Status::kCopyProtected;
        }
    }
    return Status::kOk;
}

Status Book::Open(ReadAtFn read_at, uint32_t file_size)
{
    *this = {};
    Status status = archive_.Open(std::move(read_at), file_size);
    if (status != Status::kOk) {
        return status;
    }
    status = CheckCopyProtection();
    if (status != Status::kOk) {
        return status;
    }
    std::string package_path;
    status = FindPackage(archive_, &package_path);
    if (status != Status::kOk) {
        return status;
    }
    Buffer package;
    status = archive_.Extract(package_path, kMaxPackageSize, &package);
    if (status != Status::kOk) {
        return status == Status::kNotFound ? Status::kDamaged : status;
    }
    title_ = ReadPackageTitle(package.view());

    struct ManifestItem {
        std::string_view id;
        std::string_view href;
    };
    std::vector<ManifestItem> items;
    std::vector<std::string> style_sheets;
    std::string navigation_path;
    std::string ncx_path;
    section_paths_.reserve(4096);
    MarkupReader reader(package.view());
    for (auto token = reader.Next(); token != MarkupReader::Token::kEnd; token = reader.Next()) {
        if (token != MarkupReader::Token::kOpen) {
            continue;
        }
        if (reader.Is("item")) {
            const std::string_view href = reader.Attribute("href");
            const std::string_view type = reader.Attribute("media-type");
            if (HasWord(reader.Attribute("properties"), "nav")) {
                navigation_path = ResolvePath(package_path, href);
            }
            if (type == "application/x-dtbncx+xml") {
                ncx_path = ResolvePath(package_path, href);
            } else if (type == "text/css") {
                if (style_sheets.size() < kMaxStyleSheets) {
                    style_sheets.push_back(ResolvePath(package_path, href));
                }
            } else if (type.find("html") != std::string_view::npos ||
                       type.find("xml") != std::string_view::npos) {
                items.push_back({reader.Attribute("id"), href});
            }
        } else if (reader.Is("itemref")) {
            const std::string_view id = reader.Attribute("idref");
            const auto found =
                std::find_if(items.begin(), items.end(),
                             [id](const ManifestItem& item) { return item.id == id; });
            // linear="no" marks extras such as pop-up notes, outside the reading order.
            if (found == items.end() || reader.Attribute("linear") == "no" ||
                sections_.size() >= kMaxSections) {
                continue;
            }
            const std::string path = ResolvePath(package_path, found->href);
            ZipEntry entry = {};
            if (path.size() > UINT16_MAX || !archive_.Find(path, &entry)) {
                continue;
            }
            Section section = {};
            section.path_offset = static_cast<uint32_t>(section_paths_.size());
            section.path_length = static_cast<uint16_t>(path.size());
            section.size = entry.size;
            section.size_before = total_size_;
            section_paths_ += path;
            sections_.push_back(section);
            total_size_ += entry.size;
        }
    }
    if (sections_.empty()) {
        return Status::kDamaged;
    }
    items = {};
    package.Free();

    // Missing styles or contents make a book plainer, not unreadable.
    for (const std::string& path : style_sheets) {
        Buffer css;
        const Status css_status = archive_.Extract(path, kMaxStyleSheetSize, &css);
        if (css_status == Status::kIoError) {
            return css_status;
        }
        if (css_status == Status::kOk) {
            ParseStyleSheet(css.view(), &classes_);
        }
    }
    contents_text_.reserve(4096);
    if (!navigation_path.empty()) {
        LoadContents(navigation_path, false);
    }
    if (contents_.empty() && !ncx_path.empty()) {
        LoadContents(ncx_path, true);
    }
    return Status::kOk;
}

void Book::LoadContents(std::string_view path, bool is_ncx)
{
    Buffer source;
    if (archive_.Extract(path, kMaxPackageSize, &source) != Status::kOk) {
        return;
    }
    // Both formats nest entries: <ol>/<li>/<a href> in the EPUB 3 navigation page, and
    // <navPoint> with a <text> and then a <content src> in the older NCX.
    const std::string_view level_tag = is_ncx ? "navPoint" : "ol";
    const std::string_view label_tag = is_ncx ? "text" : "a";
    MarkupReader reader(source.view());
    std::string label;
    std::string href;
    int depth = 0;
    bool in_contents = is_ncx;
    bool in_label = false;
    for (auto token = reader.Next(); token != MarkupReader::Token::kEnd; token = reader.Next()) {
        if (token == MarkupReader::Token::kText) {
            if (in_label) {
                AppendCollapsed(reader.text(), reader.is_literal(), &label);
            }
            continue;
        }
        const bool opening = token == MarkupReader::Token::kOpen;
        if (!is_ncx && reader.Is("nav")) {
            in_contents = opening && HasWord(reader.Attribute("type"), "toc");
            depth = 0;
        } else if (!in_contents) {
            continue;
        } else if (reader.Is(level_tag)) {
            depth += opening ? 1 : -1;
        } else if (reader.Is(label_tag)) {
            // Text before the first navPoint is the book's own title.
            in_label = opening && !reader.self_closing() && depth > 0;
            if (opening) {
                label.clear();
                href = reader.Attribute("href");
            } else if (!is_ncx) {
                AddContentsEntry(path, href, label, depth);
            }
        } else if (is_ncx && opening && depth > 0 && reader.Is("content")) {
            AddContentsEntry(path, reader.Attribute("src"), label, depth);
        }
    }
}

void Book::AddContentsEntry(std::string_view base, std::string_view href, std::string_view title,
                            int depth)
{
    while (!title.empty() && title.back() == ' ') {
        title.remove_suffix(1);
    }
    if (title.empty() || href.empty() || contents_.size() >= kMaxContentsEntries) {
        return;
    }
    const std::string path = ResolvePath(base, href);
    const auto found = std::find_if(sections_.begin(), sections_.end(), [&](const Section& section) {
        return SectionPath(section) == path;
    });
    if (found == sections_.end()) {
        return;
    }
    ContentsEntry entry = {};
    entry.title_offset = static_cast<uint32_t>(contents_text_.size());
    entry.title_length = static_cast<uint16_t>(title.size());
    entry.section = static_cast<uint16_t>(found - sections_.begin());
    entry.anchor_hash = FragmentHash(href);
    entry.depth = static_cast<uint8_t>(std::clamp(depth - 1, 0, 3));
    contents_text_ += title;
    contents_.push_back(entry);
}

Status Book::LoadSection(int section, ChapterText* out) const
{
    if (section < 0 || section >= section_count()) {
        return Status::kNotFound;
    }
    Buffer html;
    const Status status = archive_.Extract(SectionPath(sections_[static_cast<size_t>(section)]),
                                           kMaxSectionSize, &html);
    if (status != Status::kOk) {
        return status;
    }
    return ParseChapter(html.view(), classes_, out) ? Status::kOk : Status::kTooLarge;
}

int Book::PercentAt(int section, uint32_t offset, uint32_t section_length) const
{
    if (section < 0 || section >= section_count() || total_size_ == 0) {
        return 0;
    }
    const Section& current = sections_[static_cast<size_t>(section)];
    const uint64_t inside =
        section_length == 0
            ? 0
            : static_cast<uint64_t>(current.size) * std::min(offset, section_length) / section_length;
    return static_cast<int>((current.size_before + inside) * 100 / total_size_);
}

}  // namespace epub_engine
