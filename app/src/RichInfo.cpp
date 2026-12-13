#include "RichInfo.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace richinfo {

namespace {

void PutUtf8(std::string& out, uint32_t cp)
{
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// the next code point of UTF-8 text at i (advanced); bad bytes as Latin-1
uint32_t NextUtf8(std::string_view s, size_t& i)
{
    const auto b = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
    const unsigned char c = b(i);
    int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if (len == 0 || i + len > s.size()) {
        i++;
        return c;
    }
    uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
    for (int k = 1; k < len; k++) {
        if ((b(i + k) & 0xC0) != 0x80) {
            i++;
            return c;
        }
        cp = (cp << 6) | (b(i + k) & 0x3F);
    }
    i += len;
    return cp;
}

const uint16_t kCp1251[64] = {  // 0x80..0xBF; 0xC0..0xFF are U+0410..U+044F
    0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
    0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x0098, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
    0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
    0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457};
const uint16_t kCp1252[32] = {  // 0x80..0x9F; the rest is Latin-1
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};

uint32_t Decode(unsigned char c, int codepage)
{
    if (c < 0x80)
        return c;
    if (codepage == 1251)
        return c >= 0xC0 ? 0x0410 + (c - 0xC0) : kCp1251[c - 0x80];
    return c < 0xA0 ? kCp1252[c - 0x80] : c;
}

// a font's \fcharset as a code page; 0 for "the document's"
int CharsetCodepage(int charset)
{
    switch (charset) {
    case 0: return 1252;
    case 204: return 1251;
    default: return 0;
    }
}

void Append(Runs& runs, const Style& style, std::string_view text)
{
    if (text.empty())
        return;
    if (runs.empty() || !(runs.back().style == style))
        runs.push_back({std::string(), style});
    runs.back().text += text;
}

void Append(Runs& runs, const Style& style, uint32_t cp)
{
    std::string s;
    PutUtf8(s, cp);
    Append(runs, style, s);
}

// drop the trailing blank lines and spaces, and runs left empty
void TrimEnd(Runs& runs)
{
    while (!runs.empty()) {
        std::string& t = runs.back().text;
        while (!t.empty() && (t.back() == '\n' || t.back() == ' ' || t.back() == '\t' || t.back() == '\r'))
            t.pop_back();
        if (!t.empty())
            break;
        runs.pop_back();
    }
}

bool IsUrlStart(std::string_view s, size_t i)
{
    const auto at = [&](std::string_view p) {
        if (s.size() - i < p.size())
            return false;
        for (size_t k = 0; k < p.size(); k++)
            if (std::tolower(static_cast<unsigned char>(s[i + k])) != p[k])
                return false;
        return true;
    };
    if (i > 0 && (std::isalnum(static_cast<unsigned char>(s[i - 1])) || s[i - 1] == '/' || s[i - 1] == '.'))
        return false;
    return at("http://") || at("https://") || (at("www.") && s.size() - i > 4);
}

// the URL's length from i: to whitespace, without a trailing full stop,
// comma, bracket and the like
size_t UrlLength(std::string_view s, size_t i)
{
    size_t j = i;
    while (j < s.size() && !std::isspace(static_cast<unsigned char>(s[j])) && static_cast<unsigned char>(s[j]) >= 0x21 &&
           s[j] != '<' && s[j] != '>' && s[j] != '"')
        j++;
    while (j > i && std::strchr(".,;:!?)]}'", s[j - 1]))
        j--;
    return j - i;
}

void EscapeMarkdown(std::string& out, std::string_view text)
{
    for (const char c : text) {
        if (std::ispunct(static_cast<unsigned char>(c)))
            out += '\\';
        out += c;
    }
}

std::string ColorHex(uint32_t c)
{
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%06X", static_cast<unsigned>(c & 0xFFFFFF));
    return buf;
}

// the tags the edit box knows, at markup[i]: its length (0: none) and what it does
struct Tag {
    size_t length = 0;
    char kind = 0;  // 'b', 'i', 'u', 'f'
    bool close = false;
    uint32_t color = 0;
};

Tag TagAt(std::string_view m, size_t i)
{
    const auto starts = [&](std::string_view p) {
        if (m.size() - i < p.size())
            return false;
        for (size_t k = 0; k < p.size(); k++)
            if (std::tolower(static_cast<unsigned char>(m[i + k])) != p[k])
                return false;
        return true;
    };
    if (i >= m.size() || m[i] != '<')
        return {};
    for (const char k : {'b', 'i', 'u'}) {
        const std::string open = std::string("<") + k + ">";
        const std::string close = std::string("</") + k + ">";
        if (starts(open))
            return {3, k, false, 0};
        if (starts(close))
            return {4, k, true, 0};
    }
    if (starts("</font>"))
        return {7, 'f', true, 0};
    // <font color=#RRGGBB>, the value maybe quoted
    if (starts("<font color=")) {
        size_t j = i + 12;
        const char quote = j < m.size() && (m[j] == '"' || m[j] == '\'') ? m[j] : 0;
        if (quote)
            j++;
        if (j + 7 > m.size() || m[j] != '#')
            return {};
        for (size_t k = 1; k <= 6; k++)
            if (!std::isxdigit(static_cast<unsigned char>(m[j + k])))
                return {};
        const uint32_t rgb = static_cast<uint32_t>(std::strtoul(std::string(m.substr(j + 1, 6)).c_str(), nullptr, 16));
        j += 7;
        if (quote) {
            if (j >= m.size() || m[j] != quote)
                return {};
            j++;
        }
        if (j >= m.size() || m[j] != '>')
            return {};
        return {j + 1 - i, 'f', false, 0xFF000000u | rgb};
    }
    return {};
}

} // namespace

bool IsRtf(std::string_view info)
{
    return info.rfind("{\\rtf", 0) == 0;
}

Runs FromRtf(std::string_view rtf)
{
    struct State {
        Style style;
        bool skip = false;
        int destination = 0;  // 1 font table, 2 colour table
        int codepage = 0;     // the current font's; 0: the document's
    };
    std::vector<State> stack{State{}};
    std::map<int, int> fontCodepage;
    std::vector<uint32_t> colors;  // the colour table; entry 0 "auto"
    int colorR = 0, colorG = 0, colorB = 0;
    bool colorSet = false;
    int definingFont = -1;
    int documentCodepage = 1252;
    int uc = 1;           // \ucN: characters after \uN to drop
    int pendingSkip = 0;  // ... still to drop
    Runs runs;

    auto text = [&](uint32_t cp) {
        State& s = stack.back();
        if (pendingSkip > 0) {
            pendingSkip--;
            return;
        }
        if (s.skip || s.destination == 1)
            return;
        Append(runs, s.style, cp);
    };

    const size_t n = rtf.size();
    for (size_t i = 0; i < n; i++) {
        const char c = rtf[i];
        if (c == '{') {
            stack.push_back(stack.back());
            continue;
        }
        if (c == '}') {
            if (stack.size() > 1)
                stack.pop_back();
            continue;
        }
        if (c == '\r' || c == '\n')
            continue;
        State& s = stack.back();
        if (c != '\\') {
            if (s.destination == 2) {  // the colour table: ';' ends an entry
                if (c == ';') {
                    colors.push_back(colorSet ? 0xFF000000u | (colorR << 16) | (colorG << 8) | colorB : 0);
                    colorR = colorG = colorB = 0;
                    colorSet = false;
                }
                continue;
            }
            text(Decode(static_cast<unsigned char>(c), s.codepage ? s.codepage : documentCodepage));
            continue;
        }
        if (i + 1 >= n)
            break;
        const char d = rtf[++i];
        if (d == '\\' || d == '{' || d == '}') {
            text(static_cast<unsigned char>(d));
            continue;
        }
        if (d == '*') {
            s.skip = true;
            continue;
        }
        if (d == '\'') {
            if (i + 2 < n) {
                const int v = static_cast<int>(std::strtol(std::string(rtf.substr(i + 1, 2)).c_str(), nullptr, 16));
                i += 2;
                text(Decode(static_cast<unsigned char>(v), s.codepage ? s.codepage : documentCodepage));
            }
            continue;
        }
        if (d == '~') {
            text(0xA0);
            continue;
        }
        if (d == '_') {
            text('-');
            continue;
        }
        if (!std::isalpha(static_cast<unsigned char>(d)))
            continue;
        size_t j = i;
        while (j < n && std::isalpha(static_cast<unsigned char>(rtf[j])))
            j++;
        const std::string word(rtf.substr(i, j - i));
        bool hasNum = false;
        long num = 0;
        size_t k = j;
        if (k < n && (rtf[k] == '-' || std::isdigit(static_cast<unsigned char>(rtf[k])))) {
            num = std::strtol(std::string(rtf.substr(k, 12)).c_str(), nullptr, 10);
            hasNum = true;
            k++;
            while (k < n && std::isdigit(static_cast<unsigned char>(rtf[k])))
                k++;
        }
        if (k < n && rtf[k] == ' ')
            k++;
        i = k - 1;

        if (word == "fonttbl") {
            s.destination = 1;
        } else if (word == "colortbl") {
            s.destination = 2;
        } else if (word == "stylesheet" || word == "info" || word == "pict" || word == "header" || word == "footer" ||
                   word == "listtable" || word == "listoverridetable" || word == "rsidtbl" || word == "generator" ||
                   word == "themedata" || word == "object") {
            s.skip = true;
        } else if (s.destination == 1) {
            if (word == "f" && hasNum)
                definingFont = static_cast<int>(num);
            else if (word == "fcharset" && hasNum && definingFont >= 0)
                fontCodepage[definingFont] = CharsetCodepage(static_cast<int>(num));
        } else if (s.destination == 2) {
            if (word == "red") colorR = static_cast<int>(num), colorSet = true;
            else if (word == "green") colorG = static_cast<int>(num), colorSet = true;
            else if (word == "blue") colorB = static_cast<int>(num), colorSet = true;
        } else if (s.skip) {
            // nothing
        } else if (word == "ansicpg" && hasNum) {
            documentCodepage = static_cast<int>(num);
        } else if (word == "f" && hasNum) {
            const auto f = fontCodepage.find(static_cast<int>(num));
            s.codepage = f != fontCodepage.end() ? f->second : 0;
        } else if (word == "par" || word == "line") {
            text('\n');
        } else if (word == "tab") {
            text('\t');
        } else if (word == "b") {
            s.style.bold = !hasNum || num != 0;
        } else if (word == "i") {
            s.style.italic = !hasNum || num != 0;
        } else if (word == "ul") {
            s.style.underline = !hasNum || num != 0;
        } else if (word == "ulnone") {
            s.style.underline = false;
        } else if (word == "cf" && hasNum) {
            s.style.color = num > 0 && static_cast<size_t>(num) < colors.size() ? colors[num] : 0;
        } else if (word == "plain") {
            s.style = Style{};
        } else if (word == "uc" && hasNum) {
            uc = static_cast<int>(num);
        } else if (word == "u" && hasNum) {
            text(static_cast<uint32_t>(num < 0 ? num + 65536 : num));
            pendingSkip = uc;
        } else if (word == "emdash") {
            text(0x2014);
        } else if (word == "endash") {
            text(0x2013);
        } else if (word == "bullet") {
            text(0x2022);
        } else if (word == "lquote") {
            text(0x2018);
        } else if (word == "rquote") {
            text(0x2019);
        } else if (word == "ldblquote") {
            text(0x201C);
        } else if (word == "rdblquote") {
            text(0x201D);
        }
    }
    TrimEnd(runs);
    return runs;
}

Runs FromInfo(std::string_view info)
{
    if (IsRtf(info))
        return FromRtf(info);
    Runs runs;
    std::string text;
    for (const char c : info)  // CR LF and CR as LF
        if (c != '\r')
            text += c;
    Append(runs, Style{}, text);
    TrimEnd(runs);
    return runs;
}

std::string ToText(const Runs& runs)
{
    std::string out;
    for (const Run& r : runs)
        out += r.text;
    return out;
}

bool HasStyle(const Runs& runs)
{
    for (const Run& r : runs)
        if (!(r.style == Style{}))
            return true;
    return false;
}

std::string ToRtf(const Runs& runs)
{
    std::vector<uint32_t> colors;
    for (const Run& r : runs)
        if (r.style.color && std::find(colors.begin(), colors.end(), r.style.color) == colors.end())
            colors.push_back(r.style.color);
    std::string out = "{\\rtf1\\ansi\\ansicpg1252\\deff0{\\fonttbl{\\f0\\fnil\\fcharset0 Courier New;}}\r\n";
    if (!colors.empty()) {
        out += "{\\colortbl ;";
        for (const uint32_t c : colors) {
            char buf[48];
            std::snprintf(buf, sizeof buf, "\\red%u\\green%u\\blue%u;", (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
            out += buf;
        }
        out += "}\r\n";
    }
    out += "\\viewkind4\\uc1\\pard\\f0\\fs24 ";
    Style cur;
    for (const Run& r : runs) {
        std::string ctl;
        if (r.style.bold != cur.bold)
            ctl += r.style.bold ? "\\b" : "\\b0";
        if (r.style.italic != cur.italic)
            ctl += r.style.italic ? "\\i" : "\\i0";
        if (r.style.underline != cur.underline)
            ctl += r.style.underline ? "\\ul" : "\\ulnone";
        if (r.style.color != cur.color) {
            const size_t idx = r.style.color ? std::find(colors.begin(), colors.end(), r.style.color) - colors.begin() + 1 : 0;
            ctl += "\\cf" + std::to_string(idx);
        }
        if (!ctl.empty())
            out += ctl + ' ';
        cur = r.style;
        const std::string_view t = r.text;
        for (size_t i = 0; i < t.size();) {
            const uint32_t cp = NextUtf8(t, i);
            if (cp == '\n') {
                out += "\r\n\\par ";
            } else if (cp == '\t') {
                out += "\\tab ";
            } else if (cp == '\\' || cp == '{' || cp == '}') {
                out += '\\';
                out += static_cast<char>(cp);
            } else if (cp >= 0x20 && cp < 0x80) {
                out += static_cast<char>(cp);
            } else if (cp < 0x20) {
                // other control characters: not in RTF text
            } else if (cp < 0x10000) {
                out += "\\u" + std::to_string(static_cast<int16_t>(cp)) + '?';
            } else {
                const uint32_t v = cp - 0x10000;
                out += "\\u" + std::to_string(static_cast<int16_t>(0xD800 + (v >> 10))) + '?';
                out += "\\u" + std::to_string(static_cast<int16_t>(0xDC00 + (v & 0x3FF))) + '?';
            }
        }
    }
    out += "\r\n\\par }\r\n";
    return out;
}

std::string ToMarkdown(const Runs& runs)
{
    // split into lines of styled pieces, tabs as spaces to the next 4
    struct Piece {
        std::string text;
        Style style;
    };
    std::vector<std::vector<Piece>> lines(1);
    int column = 0;
    for (const Run& r : runs) {
        for (size_t i = 0; i < r.text.size();) {
            const size_t start = i;
            const uint32_t cp = NextUtf8(r.text, i);
            if (cp == '\n') {
                lines.emplace_back();
                column = 0;
                continue;
            }
            auto& line = lines.back();
            if (line.empty() || !(line.back().style == r.style))
                line.push_back({std::string(), r.style});
            if (cp == '\t') {
                const int spaces = 4 - column % 4;
                line.back().text.append(spaces, ' ');
                column += spaces;
            } else {
                line.back().text.append(r.text, start, i - start);
                column++;
            }
        }
    }

    static const char* kZwsp = "\xE2\x80\x8B";  // zero-width space: keeps ** and * flanking whatever is next to them
    static const char* kNbsp = "\xC2\xA0";
    std::string out;
    for (size_t l = 0; l < lines.size(); l++) {
        if (l > 0)
            out += '\n';
        bool leading = true;
        bool any = false;
        for (const Piece& p : lines[l]) {
            // leading spaces as no-break spaces: Markdown drops them
            std::string text;
            for (const char c : p.text) {
                if (leading && c == ' ') {
                    text += kNbsp;
                    continue;
                }
                leading = false;
                text += c;
            }
            if (text.empty())
                continue;
            any = true;
            const Style& s = p.style;
            std::string open, close;
            if (s.color) {
                open += "<font color='" + ColorHex(s.color) + "'>";
                close = "</font>" + close;
            }
            if (s.underline) {
                open += "<u>";
                close = "</u>" + close;
            }
            if (s.bold) {
                open += std::string(kZwsp) + "**" + kZwsp;
                close = std::string(kZwsp) + "**" + kZwsp + close;
            }
            if (s.italic) {
                open += std::string(kZwsp) + "*" + kZwsp;
                close = std::string(kZwsp) + "*" + kZwsp + close;
            }
            out += open;
            for (size_t i = 0; i < text.size();) {
                if (IsUrlStart(text, i)) {
                    const size_t len = UrlLength(text, i);
                    if (len > 4) {
                        const std::string url(text.substr(i, len));
                        out += '[';
                        EscapeMarkdown(out, url);
                        out += "](<";
                        out += url.rfind("www.", 0) == 0 ? "http://" + url : url;
                        out += ">)";
                        i += len;
                        continue;
                    }
                }
                const size_t next = [&] {
                    size_t j = i + 1;
                    while (j < text.size() && !IsUrlStart(text, j))
                        j++;
                    return j;
                }();
                EscapeMarkdown(out, std::string_view(text).substr(i, next - i));
                i = next;
            }
            out += close;
        }
        if (!any)
            out += kNbsp;  // an empty line keeps its height
    }
    return out;
}

std::string ToMarkup(const Runs& runs)
{
    // the tags and the text as one stream, so the escaping can look ahead
    struct Ch {
        char c;
        bool tag;
    };
    std::vector<Ch> chars;
    const auto tag = [&](const std::string& t) {
        for (const char c : t)
            chars.push_back({c, true});
    };
    Style cur;
    const auto closeTo = [&](const Style& to) {
        // close what changes, innermost first, so the tags nest
        if (cur.italic && !to.italic) tag("</i>"), cur.italic = false;
        if (cur.bold && !to.bold) tag("</b>"), cur.bold = false;
        if (cur.underline && !to.underline) tag("</u>"), cur.underline = false;
        if (cur.color && cur.color != to.color) tag("</font>"), cur.color = 0;
    };
    for (const Run& r : runs) {
        closeTo(r.style);
        if (r.style.color && r.style.color != cur.color)
            tag("<font color=" + ColorHex(r.style.color) + ">");
        if (r.style.underline && !cur.underline)
            tag("<u>");
        if (r.style.bold && !cur.bold)
            tag("<b>");
        if (r.style.italic && !cur.italic)
            tag("<i>");
        cur = r.style;
        for (const char c : r.text)
            chars.push_back({c, false});
    }
    closeTo(Style{});

    // a '<' that could start a tag, and a '\' before a '\' or a '<', get a '\'
    std::string out;
    for (size_t k = 0; k < chars.size(); k++) {
        const Ch& ch = chars[k];
        if (!ch.tag && k + 1 < chars.size()) {
            const char next = chars[k + 1].c;
            if (ch.c == '<' && !chars[k + 1].tag && std::strchr("bBiIuUfF/", next))
                out += '\\';
            else if (ch.c == '\\' && (next == '\\' || next == '<'))
                out += '\\';
        }
        out += ch.c;
    }
    return out;
}

Runs FromMarkup(std::string_view m)
{
    Runs runs;
    Style style;
    std::vector<uint32_t> colors;  // <font> nests
    for (size_t i = 0; i < m.size();) {
        const char c = m[i];
        if (c == '\\' && i + 1 < m.size() && (m[i + 1] == '\\' || m[i + 1] == '<')) {
            Append(runs, style, m.substr(i + 1, 1));
            i += 2;
            continue;
        }
        if (c == '<') {
            const Tag tag = TagAt(m, i);
            if (tag.length > 0) {
                switch (tag.kind) {
                case 'b': style.bold = !tag.close; break;
                case 'i': style.italic = !tag.close; break;
                case 'u': style.underline = !tag.close; break;
                case 'f':
                    if (tag.close) {
                        if (!colors.empty())
                            colors.pop_back();
                    } else {
                        colors.push_back(tag.color);
                    }
                    style.color = colors.empty() ? 0 : colors.back();
                    break;
                }
                i += tag.length;
                continue;
            }
        }
        if (c == '\r') {
            i++;
            continue;
        }
        Append(runs, style, m.substr(i, 1));
        i++;
    }
    return runs;
}

Edit Toggle(std::string_view markup, int anchor, int cursor, std::string_view tag)
{
    const auto clampOff = [&](int v) { return static_cast<size_t>(std::clamp(v, 0, static_cast<int>(markup.size()))); };
    const size_t a = clampOff(anchor), c = clampOff(cursor);
    const size_t from = std::min(a, c), to = std::max(a, c);
    const std::string open = "<" + std::string(tag) + ">";
    const std::string close = "</" + std::string(tag) + ">";
    std::string text(markup);
    Edit e;
    if (from >= open.size() && markup.substr(from - open.size(), open.size()) == open &&
        markup.substr(to, close.size()) == close) {
        // already round it: take it off
        text.erase(to, close.size());
        text.erase(from - open.size(), open.size());
        const int f = static_cast<int>(from - open.size()), t = static_cast<int>(to - open.size());
        e.anchor = a <= c ? f : t;
        e.cursor = a <= c ? t : f;
    } else {
        text.insert(to, close);
        text.insert(from, open);
        const int f = static_cast<int>(from + open.size()), t = static_cast<int>(to + open.size());
        e.anchor = a <= c ? f : t;
        e.cursor = a <= c ? t : f;
    }
    e.text = std::move(text);
    return e;
}

std::string ToInfo(std::string_view markup, bool wasRtf)
{
    const Runs runs = FromMarkup(markup);
    if (!wasRtf && !HasStyle(runs))
        return ToText(runs);
    return ToRtf(runs);
}

} // namespace richinfo
