// The module's info text (vtm.Info): RTF, as the Delphi TRichEdit and the C#
// RichTextBox wrote it, or plain text. The Info tab shows it styled (bold,
// italic, underline, colours, links) through Slint's StyledText, which takes
// Markdown, and edits it as text with <b> <i> <u> <font color=#RRGGBB> tags,
// which the B, I and U buttons put round the selection. It is stored back as
// RTF, so the original and the C# port read what this one writes.
//
//   RTF --FromRtf--> runs --ToMarkdown--> StyledText (view)
//                        --ToMarkup-----> the edit box --FromMarkup--> runs --ToRtf--> vtm.Info
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace richinfo {

struct Style {
    bool bold = false;
    bool italic = false;
    bool underline = false;
    uint32_t color = 0;  // 0: the default; else 0xFF000000 | 0xRRGGBB
    bool operator==(const Style&) const = default;
};

// A stretch of text in one style; '\n' ends a line, '\t' is a tab.
struct Run {
    std::string text;  // UTF-8
    Style style;
};
using Runs = std::vector<Run>;

bool IsRtf(std::string_view info);

// RTF (\b \i \ul \cf, the colour and font tables, \'xx in the font's code
// page: Windows-1251 for a Cyrillic font, else \ansicpg or Windows-1252, \u)
// to runs. The trailing blank lines and spaces go.
Runs FromRtf(std::string_view rtf);
// vtm.Info as it is: RTF, or plain text in one run
Runs FromInfo(std::string_view info);

std::string ToText(const Runs& runs);
bool HasStyle(const Runs& runs);

// runs to RTF, in Courier New 12pt as the originals: \b \i \ul \cfN with a
// colour table, \uN? for anything outside ASCII
std::string ToRtf(const Runs& runs);

// runs to the Markdown Slint's StyledText takes. Every line is a line (soft
// breaks), all ASCII punctuation is escaped, leading spaces are no-break
// spaces so ASCII art keeps its shape, and http(s):// and www. become links.
std::string ToMarkdown(const Runs& runs);

// The edit box's text: the tags round styled text. A '<' that would start a
// tag, and a '\' before a '<' or a '\', get a '\' before them.
std::string ToMarkup(const Runs& runs);
Runs FromMarkup(std::string_view markup);

// What the B, I and U buttons do: tag ("b", "i" or "u") round the selection
// [anchor, cursor) of markup (byte offsets, either order), or take it off if
// it's already right round it. The selection is moved to stay on the text.
struct Edit {
    std::string text;
    int anchor = 0;
    int cursor = 0;
};
Edit Toggle(std::string_view markup, int anchor, int cursor, std::string_view tag);

// What to store for the edit box's text: plain text when the info was plain
// and nothing is styled, else RTF
std::string ToInfo(std::string_view markup, bool wasRtf);

} // namespace richinfo
