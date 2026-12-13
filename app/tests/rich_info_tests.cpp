// richinfo:: tests (app/src/RichInfo): the Info tab's RTF, Markdown and edit
// markup, on hand-made texts and on the demo songs' info.
//
//   rich_info_tests [demo songs dir]

#include "RichInfo.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#ifndef VT_DEMO_SONGS
#define VT_DEMO_SONGS ""
#endif

namespace {

int failures = 0;
int checks = 0;

#define CHECK(cond)                                                    \
    do {                                                               \
        checks++;                                                      \
        if (!(cond)) {                                                 \
            failures++;                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                              \
    } while (0)

using namespace richinfo;

bool Same(const Runs& a, const Runs& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); i++)
        if (a[i].text != b[i].text || !(a[i].style == b[i].style))
            return false;
    return true;
}

void Dump(const Runs& r)
{
    for (const Run& x : r)
        std::printf("  [%c%c%c %08X] \"%s\"\n", x.style.bold ? 'B' : '-', x.style.italic ? 'I' : '-',
                    x.style.underline ? 'U' : '-', x.style.color, x.text.c_str());
}

// both round trips give the runs back
void RoundTrips(const Runs& runs, const char* what)
{
    const Runs viaMarkup = FromMarkup(ToMarkup(runs));
    const Runs viaRtf = FromRtf(ToRtf(runs));
    const bool m = Same(viaMarkup, runs), r = Same(viaRtf, runs);
    CHECK(m);
    CHECK(r);
    if (!m || !r) {
        std::printf("  %s: runs\n", what);
        Dump(runs);
        if (!m) {
            std::printf("  markup: %s\n", ToMarkup(runs).c_str());
            Dump(viaMarkup);
        }
        if (!r) {
            std::printf("  rtf: %s\n", ToRtf(runs).c_str());
            Dump(viaRtf);
        }
    }
}

void TestRtf()
{
    const Runs r = FromRtf("{\\rtf1\\ansi\\ansicpg1252\\deff0{\\fonttbl{\\f0\\fnil\\fcharset0 Courier New;}{\\f1\\fnil Courier New;}}\r\n"
                           "\\viewkind4\\uc1\\pard\\lang1033\\f0\\fs24 I love VORTEX!!!\r\n\\par \r\n\\par --\r\n"
                           "\\par \\b Fatalsnipe\\b0 \r\n\\par 18.04.2019\\lang1049\\f1 \r\n\\par }");
    CHECK(ToText(r) == "I love VORTEX!!!\n\n--\nFatalsnipe\n18.04.2019");
    CHECK(r.size() == 3 && r[1].text == "Fatalsnipe" && r[1].style.bold && !r[0].style.bold);

    // a Cyrillic font's \'xx in Windows-1251, another font's in 1252; \u
    const Runs c = FromRtf("{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0\\fnil Courier New;}{\\f1\\fnil\\fcharset204{\\*\\fname Courier New;}Courier New CYR;}}"
                           "\\pard\\f0 a\\'e9 \\f1\\'df\\'c6\\'b8 \\u8364?x\\par }");
    CHECK(ToText(c) == "a\xC3\xA9 \xD0\xAF\xD0\x96\xD1\x91 \xE2\x82\xACx");

    // colours, underline, italic, \plain, escapes
    const Runs s = FromRtf("{\\rtf1{\\colortbl ;\\red255\\green0\\blue0;\\red0\\green128\\blue255;}"
                           "\\cf1 red\\cf2\\ul  blue\\ulnone\\i  it\\plain  \\{x\\}\\\\\\tab y}");
    CHECK(s.size() == 4);
    if (s.size() == 4) {
        CHECK(s[0].text == "red" && s[0].style.color == 0xFFFF0000u);
        CHECK(s[1].text == " blue" && s[1].style.color == 0xFF0080FFu && s[1].style.underline);
        CHECK(s[2].text == " it" && s[2].style.italic && !s[2].style.underline);
        CHECK(s[3].text == " {x}\\\ty" && s[3].style == Style{});
    }
    RoundTrips(s, "colours");

    // plain text stays plain
    CHECK(ToText(FromInfo("line 1\r\nline 2\r\n\r\n")) == "line 1\nline 2");
    CHECK(ToInfo("just text", false) == "just text");
    CHECK(IsRtf(ToInfo("<b>bold</b>", false)));
}

void TestMarkup()
{
    // text that looks like tags, and backslashes before them, survive
    Runs r;
    r.push_back({"a <b> c \\<u> d \\\\ e <i", {}});
    r.push_back({"bold\\", {true, false, false, 0}});
    r.push_back({"<both>\\", {true, true, false, 0}});
    r.push_back({"x \\", {false, false, true, 0xFF00FF00u}});
    RoundTrips(r, "markup");
    CHECK(ToMarkup({{"plain <  > art \\o/", {}}}) == "plain <  > art \\o/");

    const Runs m = FromMarkup("x <b>bold <i>both</i></b> <u>under</u> <font color=#FF0000>red</font> <FONT COLOR='#00ff00'>g</font>");
    CHECK(m.size() == 9);
    if (m.size() == 9) {
        CHECK(m[1].text == "bold " && m[1].style.bold);
        CHECK(m[2].text == "both" && m[2].style.bold && m[2].style.italic);
        CHECK(m[4].text == "under" && m[4].style.underline);
        CHECK(m[6].text == "red" && m[6].style.color == 0xFFFF0000u);
        CHECK(m[8].text == "g" && m[8].style.color == 0xFF00FF00u);
    }

    // the B button round the selection, and again to take it off
    Edit e = Toggle("one two three", 4, 7, "b");
    CHECK(e.text == "one <b>two</b> three" && e.anchor == 7 && e.cursor == 10);
    e = Toggle(e.text, e.anchor, e.cursor, "b");
    CHECK(e.text == "one two three" && e.anchor == 4 && e.cursor == 7);
    e = Toggle("one two", 7, 4, "u");  // selected leftwards
    CHECK(e.text == "one <u>two</u>" && e.anchor == 10 && e.cursor == 7);
}

void TestMarkdown()
{
    const std::string nb = "\xC2\xA0", zw = "\xE2\x80\x8B";
    // punctuation escaped, leading spaces kept, empty lines kept
    CHECK(ToMarkdown({{"  *a*_b\n\n# c", {}}}) == nb + nb + "\\*a\\*\\_b\n" + nb + "\n\\# c");
    // styles, flanked by zero-width spaces
    CHECK(ToMarkdown({{"x", {true, false, false, 0}}}) == zw + "**" + zw + "x" + zw + "**" + zw);
    CHECK(ToMarkdown({{"x", {false, false, true, 0xFFFF0000u}}}) == "<font color='#FF0000'><u>x</u></font>");
    // links
    CHECK(ToMarkdown({{"see https://soundcloud.com/n1k-o.", {}}}) ==
          "see [https\\:\\/\\/soundcloud\\.com\\/n1k\\-o](<https://soundcloud.com/n1k-o>)\\.");
    CHECK(ToMarkdown({{"www.zxart.ee", {}}}) == "[www\\.zxart\\.ee](<http://www.zxart.ee>)");
    // tabs to the next 4
    CHECK(ToMarkdown({{"a\tb", {}}}) == "a   b");
}

std::string InfoOf(const std::filesystem::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string s = ss.str();
    const size_t a = s.find("[Info]");
    const size_t b = s.find("[/Info]");
    if (a == std::string::npos || b == std::string::npos || b < a)
        return {};
    size_t from = a + 6;
    while (from < b && (s[from] == '\r' || s[from] == '\n'))
        from++;
    return s.substr(from, b - from);
}

void TestDemoSongs(const std::string& dir)
{
    if (dir.empty() || !std::filesystem::is_directory(dir)) {
        std::printf("  demo songs: skipped (%s not there)\n", dir.c_str());
        return;
    }
    int n = 0;
    for (const auto& e : std::filesystem::directory_iterator(dir)) {
        if (e.path().extension() != ".vt2")
            continue;
        const std::string info = InfoOf(e.path());
        if (!IsRtf(info))
            continue;
        n++;
        const Runs runs = FromRtf(info);
        const std::string text = ToText(runs);
        CHECK(!text.empty());
        CHECK(text.find('\\') == std::string::npos || text.find("\\par") == std::string::npos);
        CHECK(text.find("rtf1") == std::string::npos && text.find("Courier") == std::string::npos);
        RoundTrips(runs, e.path().filename().string().c_str());
        // what the edit box shows goes back to the same RTF
        CHECK(ToInfo(ToMarkup(runs), true) == ToRtf(runs));
    }
    std::printf("  demo songs: %d RTF infos\n", n);
    CHECK(n >= 5);
}

} // namespace

int main(int argc, char** argv)
{
    TestRtf();
    TestMarkup();
    TestMarkdown();
    TestDemoSongs(argc > 1 ? argv[1] : VT_DEMO_SONGS);
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
