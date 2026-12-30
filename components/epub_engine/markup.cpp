#include "markup.h"

#include <algorithm>
#include <cstring>
#include <iterator>

#include "book_text/utf8.h"

namespace epub_engine {
namespace {

struct NamedEntity {
    const char* name;
    uint16_t codepoint;
};

// The HTML 4 set plus &apos;, sorted by name.
constexpr NamedEntity kEntities[] = {
    {"AElig", 198}, {"Aacute", 193}, {"Acirc", 194}, {"Agrave", 192}, {"Alpha", 913},
    {"Aring", 197}, {"Atilde", 195}, {"Auml", 196}, {"Beta", 914}, {"Ccedil", 199}, {"Chi", 935},
    {"Dagger", 8225}, {"Delta", 916}, {"ETH", 208}, {"Eacute", 201}, {"Ecirc", 202},
    {"Egrave", 200}, {"Epsilon", 917}, {"Eta", 919}, {"Euml", 203}, {"Gamma", 915}, {"Iacute", 205},
    {"Icirc", 206}, {"Igrave", 204}, {"Iota", 921}, {"Iuml", 207}, {"Kappa", 922}, {"Lambda", 923},
    {"Mu", 924}, {"Ntilde", 209}, {"Nu", 925}, {"OElig", 338}, {"Oacute", 211}, {"Ocirc", 212},
    {"Ograve", 210}, {"Omega", 937}, {"Omicron", 927}, {"Oslash", 216}, {"Otilde", 213},
    {"Ouml", 214}, {"Phi", 934}, {"Pi", 928}, {"Prime", 8243}, {"Psi", 936}, {"Rho", 929},
    {"Scaron", 352}, {"Sigma", 931}, {"THORN", 222}, {"Tau", 932}, {"Theta", 920}, {"Uacute", 218},
    {"Ucirc", 219}, {"Ugrave", 217}, {"Upsilon", 933}, {"Uuml", 220}, {"Xi", 926}, {"Yacute", 221},
    {"Yuml", 376}, {"Zeta", 918}, {"aacute", 225}, {"acirc", 226}, {"acute", 180}, {"aelig", 230},
    {"agrave", 224}, {"alefsym", 8501}, {"alpha", 945}, {"amp", 38}, {"and", 8743}, {"ang", 8736},
    {"apos", 39}, {"aring", 229}, {"asymp", 8776}, {"atilde", 227}, {"auml", 228}, {"bdquo", 8222},
    {"beta", 946}, {"brvbar", 166}, {"bull", 8226}, {"cap", 8745}, {"ccedil", 231}, {"cedil", 184},
    {"cent", 162}, {"chi", 967}, {"circ", 710}, {"clubs", 9827}, {"cong", 8773}, {"copy", 169},
    {"crarr", 8629}, {"cup", 8746}, {"curren", 164}, {"dArr", 8659}, {"dagger", 8224},
    {"darr", 8595}, {"deg", 176}, {"delta", 948}, {"diams", 9830}, {"divide", 247}, {"eacute", 233},
    {"ecirc", 234}, {"egrave", 232}, {"empty", 8709}, {"emsp", 8195}, {"ensp", 8194},
    {"epsilon", 949}, {"equiv", 8801}, {"eta", 951}, {"eth", 240}, {"euml", 235}, {"euro", 8364},
    {"exist", 8707}, {"fnof", 402}, {"forall", 8704}, {"frac12", 189}, {"frac14", 188},
    {"frac34", 190}, {"frasl", 8260}, {"gamma", 947}, {"ge", 8805}, {"gt", 62}, {"hArr", 8660},
    {"harr", 8596}, {"hearts", 9829}, {"hellip", 8230}, {"iacute", 237}, {"icirc", 238},
    {"iexcl", 161}, {"igrave", 236}, {"image", 8465}, {"infin", 8734}, {"int", 8747}, {"iota", 953},
    {"iquest", 191}, {"isin", 8712}, {"iuml", 239}, {"kappa", 954}, {"lArr", 8656}, {"lambda", 955},
    {"lang", 9001}, {"laquo", 171}, {"larr", 8592}, {"lceil", 8968}, {"ldquo", 8220}, {"le", 8804},
    {"lfloor", 8970}, {"lowast", 8727}, {"loz", 9674}, {"lrm", 8206}, {"lsaquo", 8249},
    {"lsquo", 8216}, {"lt", 60}, {"macr", 175}, {"mdash", 8212}, {"micro", 181}, {"middot", 183},
    {"minus", 8722}, {"mu", 956}, {"nabla", 8711}, {"nbsp", 160}, {"ndash", 8211}, {"ne", 8800},
    {"ni", 8715}, {"not", 172}, {"notin", 8713}, {"nsub", 8836}, {"ntilde", 241}, {"nu", 957},
    {"oacute", 243}, {"ocirc", 244}, {"oelig", 339}, {"ograve", 242}, {"oline", 8254},
    {"omega", 969}, {"omicron", 959}, {"oplus", 8853}, {"or", 8744}, {"ordf", 170}, {"ordm", 186},
    {"oslash", 248}, {"otilde", 245}, {"otimes", 8855}, {"ouml", 246}, {"para", 182},
    {"part", 8706}, {"permil", 8240}, {"perp", 8869}, {"phi", 966}, {"pi", 960}, {"piv", 982},
    {"plusmn", 177}, {"pound", 163}, {"prime", 8242}, {"prod", 8719}, {"prop", 8733}, {"psi", 968},
    {"quot", 34}, {"rArr", 8658}, {"radic", 8730}, {"rang", 9002}, {"raquo", 187}, {"rarr", 8594},
    {"rceil", 8969}, {"rdquo", 8221}, {"real", 8476}, {"reg", 174}, {"rfloor", 8971}, {"rho", 961},
    {"rlm", 8207}, {"rsaquo", 8250}, {"rsquo", 8217}, {"sbquo", 8218}, {"scaron", 353},
    {"sdot", 8901}, {"sect", 167}, {"shy", 173}, {"sigma", 963}, {"sigmaf", 962}, {"sim", 8764},
    {"spades", 9824}, {"sub", 8834}, {"sube", 8838}, {"sum", 8721}, {"sup", 8835}, {"sup1", 185},
    {"sup2", 178}, {"sup3", 179}, {"supe", 8839}, {"szlig", 223}, {"tau", 964}, {"there4", 8756},
    {"theta", 952}, {"thetasym", 977}, {"thinsp", 8201}, {"thorn", 254}, {"tilde", 732},
    {"times", 215}, {"trade", 8482}, {"uArr", 8657}, {"uacute", 250}, {"uarr", 8593},
    {"ucirc", 251}, {"ugrave", 249}, {"uml", 168}, {"upsih", 978}, {"upsilon", 965}, {"uuml", 252},
    {"weierp", 8472}, {"xi", 958}, {"yacute", 253}, {"yen", 165}, {"yuml", 255}, {"zeta", 950},
    {"zwj", 8205}, {"zwnj", 8204},
};

constexpr size_t kMaxEntityLength = 10;

char Lower(char c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
}

bool IsSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

std::string_view LocalName(std::string_view name)
{
    const size_t colon = name.rfind(':');
    return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

}  // namespace

uint32_t HashText(std::string_view text)
{
    uint32_t hash = 2166136261U;
    for (const char c : text) {
        hash = (hash ^ static_cast<uint8_t>(c)) * 16777619U;
    }
    return hash;
}

bool EqualsIgnoreCase(std::string_view left, std::string_view right)
{
    return left.size() == right.size() &&
           std::equal(left.begin(), left.end(), right.begin(),
                      [](char a, char b) { return Lower(a) == Lower(b); });
}

bool DecodeEntity(std::string_view raw, size_t* pos, uint32_t* codepoint)
{
    const size_t end = raw.substr(*pos, kMaxEntityLength + 2).find(';');
    if (end == std::string_view::npos || end < 2) {
        return false;
    }
    const std::string_view name = raw.substr(*pos + 1, end - 1);
    uint32_t value = 0;
    if (name[0] == '#') {
        const bool hex = name.size() > 1 && Lower(name[1]) == 'x';
        const std::string_view digits = name.substr(hex ? 2 : 1);
        if (digits.empty()) {
            return false;
        }
        for (const char c : digits) {
            const char lower = Lower(c);
            uint32_t digit = 0;
            if (lower >= '0' && lower <= '9') {
                digit = static_cast<uint32_t>(lower - '0');
            } else if (hex && lower >= 'a' && lower <= 'f') {
                digit = static_cast<uint32_t>(lower - 'a' + 10);
            } else {
                return false;
            }
            value = value * (hex ? 16 : 10) + digit;
            if (value > 0x10FFFF) {
                return false;
            }
        }
        if (value == 0) {
            return false;
        }
        // Windows-1252 numbers are common in converted books.
        static constexpr uint16_t kWindows1252[] = {
            0x20AC, 0x81,   0x201A, 0x192,  0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160,
            0x2039, 0x152,  0x8D,   0x17D,  0x8F,   0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
            0x2013, 0x2014, 0x2DC,  0x2122, 0x161,  0x203A, 0x153,  0x9D,   0x17E, 0x178};
        if (value >= 0x80 && value < 0xA0) {
            value = kWindows1252[value - 0x80];
        }
    } else {
        const auto* found = std::lower_bound(
            std::begin(kEntities), std::end(kEntities), name,
            [](const NamedEntity& entity, std::string_view key) { return entity.name < key; });
        if (found == std::end(kEntities) || name != found->name) {
            return false;
        }
        value = found->codepoint;
    }
    *pos += end + 1;
    *codepoint = value;
    return true;
}

void AppendDecoded(std::string_view raw, std::string* out)
{
    size_t pos = 0;
    while (pos < raw.size()) {
        uint32_t codepoint = 0;
        if (raw[pos] == '&' && DecodeEntity(raw, &pos, &codepoint)) {
            char encoded[4];
            out->append(encoded, book_text::EncodeUtf8(codepoint, encoded));
        } else {
            out->push_back(raw[pos++]);
        }
    }
}

MarkupReader::Token MarkupReader::Next()
{
    while (pos_ < source_.size()) {
        is_literal_ = false;
        if (source_[pos_] != '<') {
            const size_t end = std::min(source_.find('<', pos_), source_.size());
            text_ = source_.substr(pos_, end - pos_);
            pos_ = end;
            return Token::kText;
        }

        const std::string_view rest = source_.substr(pos_);
        const auto skip_past = [this](std::string_view marker) {
            const size_t found = source_.find(marker, pos_);
            pos_ = found == std::string_view::npos ? source_.size() : found + marker.size();
        };
        if (rest.substr(0, 4) == "<!--") {
            skip_past("-->");
            continue;
        }
        if (rest.substr(0, 9) == "<![CDATA[") {
            const size_t begin = pos_ + 9;
            const size_t end = std::min(source_.find("]]>", begin), source_.size());
            text_ = source_.substr(begin, end - begin);
            pos_ = std::min(end + 3, source_.size());
            is_literal_ = true;
            return Token::kText;
        }
        if (rest.substr(0, 2) == "<?") {
            skip_past("?>");
            continue;
        }
        if (rest.substr(0, 2) == "<!") {
            // A doctype may hold an internal subset in brackets, with its own '>' characters.
            const size_t bracket = rest.find('[');
            const size_t close = rest.find('>');
            skip_past(bracket < close ? "]>" : ">");
            continue;
        }

        const bool closing = rest.size() > 1 && rest[1] == '/';
        size_t pos = pos_ + (closing ? 2 : 1);
        const size_t name_begin = pos;
        while (pos < source_.size() && !IsSpace(source_[pos]) && source_[pos] != '>' &&
               source_[pos] != '/') {
            ++pos;
        }
        if (pos == name_begin) {
            // A stray '<' in the text.
            text_ = source_.substr(pos_, 1);
            ++pos_;
            return Token::kText;
        }
        name_ = LocalName(source_.substr(name_begin, pos - name_begin));
        const size_t attributes_begin = pos;
        char quote = 0;
        while (pos < source_.size() && (quote != 0 || source_[pos] != '>')) {
            const char c = source_[pos];
            if (quote != 0) {
                quote = c == quote ? 0 : quote;
            } else if (c == '"' || c == '\'') {
                quote = c;
            }
            ++pos;
        }
        attributes_ = source_.substr(attributes_begin, pos - attributes_begin);
        self_closing_ = !closing && !attributes_.empty() && attributes_.back() == '/';
        pos_ = std::min(pos + 1, source_.size());
        return closing ? Token::kClose : Token::kOpen;
    }
    return Token::kEnd;
}

std::string_view MarkupReader::Attribute(std::string_view name) const
{
    size_t pos = 0;
    const auto skip_spaces = [&]() {
        while (pos < attributes_.size() && IsSpace(attributes_[pos])) {
            ++pos;
        }
    };
    while (pos < attributes_.size()) {
        skip_spaces();
        const size_t begin = pos;
        while (pos < attributes_.size() && !IsSpace(attributes_[pos]) && attributes_[pos] != '=') {
            ++pos;
        }
        const std::string_view key = attributes_.substr(begin, pos - begin);
        skip_spaces();
        if (pos >= attributes_.size() || attributes_[pos] != '=') {
            if (pos == begin) {
                ++pos;
            }
            continue;
        }
        ++pos;
        skip_spaces();
        std::string_view value = {};
        if (pos < attributes_.size() && (attributes_[pos] == '"' || attributes_[pos] == '\'')) {
            const size_t end = std::min(attributes_.find(attributes_[pos], pos + 1),
                                        attributes_.size());
            value = attributes_.substr(pos + 1, end - pos - 1);
            pos = std::min(end + 1, attributes_.size());
        } else {
            const size_t value_begin = pos;
            while (pos < attributes_.size() && !IsSpace(attributes_[pos])) {
                ++pos;
            }
            value = attributes_.substr(value_begin, pos - value_begin);
        }
        if (EqualsIgnoreCase(LocalName(key), name)) {
            return value;
        }
    }
    return {};
}

std::string MarkupReader::DecodedAttribute(std::string_view name) const
{
    std::string value;
    AppendDecoded(Attribute(name), &value);
    return value;
}

}  // namespace epub_engine
