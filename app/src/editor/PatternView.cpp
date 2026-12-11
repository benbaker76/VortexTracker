#include "editor/PatternView.h"

#include <algorithm>
#include <cstdio>

namespace editor {

namespace {

const char* NoteNames[12] = {"C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"};

char HexDigit(int v)
{
    v &= 15;
    return static_cast<char>(v < 10 ? '0' + v : 'A' + v - 10);
}

// a 0 that means "nothing here" is shown as a dot, as the tracker does
char HexOrDot(int v) { return v ? HexDigit(v) : '.'; }

// sample numbers run to 31: 1-9 then A-V
char SampleDigit(int v)
{
    if (!v)
        return '.';
    return static_cast<char>(v < 10 ? '0' + v : 'A' + v - 10);
}

} // namespace

std::string PatternView::LineText(const vt::Pattern& pattern, int line)
{
    const vt::Line& l = pattern.Lines[static_cast<size_t>(line)];
    std::string s;
    char buf[16];
    std::snprintf(buf, sizeof buf, "%02X|", line & 0xFF);
    s += buf;
    if (l.Envelope)
        std::snprintf(buf, sizeof buf, "%04X|", l.Envelope);
    else
        std::snprintf(buf, sizeof buf, "....|");
    s += buf;
    if (l.Noise)
        std::snprintf(buf, sizeof buf, "%02X", l.Noise);
    else
        std::snprintf(buf, sizeof buf, "..");
    s += buf;
    for (const vt::ChannelLine& c : l.Channel) {
        s += '|';
        if (c.Note >= 0)
            s += std::string(NoteNames[c.Note % 12]) + static_cast<char>('1' + c.Note / 12);
        else if (c.Note == -2)
            s += "R--";
        else
            s += "---";
        s += ' ';
        s += SampleDigit(c.Sample);
        s += HexOrDot(c.Envelope);
        s += HexOrDot(c.Ornament);
        s += HexOrDot(c.Volume);
        s += ' ';
        const vt::AdditionalCommand& cmd = c.AdditionalCommand;
        if (cmd.Number || cmd.Delay || cmd.Parameter) {
            s += HexOrDot(cmd.Number);
            s += HexOrDot(cmd.Delay);
            s += HexDigit(cmd.Parameter >> 4);
            s += HexDigit(cmd.Parameter);
        } else {
            s += "....";
        }
    }
    return s;
}

int PatternView::VisibleLines() const { return cellH_ > 0 ? static_cast<int>(rect_.h / cellH_) : 0; }

uint32_t PatternView::columnColour(int column) const
{
    // 0-1 line, 3-6 envelope, 8-9 noise, then from 10 three 14-character
    // channel blocks: |NNN SEOV CDPP
    if (column < 2)
        return theme_.lineNumbers;
    if (column < 10)
        return theme_.text;
    const int c = (column - 10) % 14;
    if (c == 0)
        return theme_.separator;
    if (c <= 3)
        return theme_.note;
    if (c == 5)
        return theme_.sample;
    if (c == 6)
        return theme_.text;
    if (c == 7)
        return theme_.ornament;
    if (c == 8)
        return theme_.volume;
    if (c >= 10)
        return theme_.command;
    return theme_.text;
}

void PatternView::Draw(gfx::MsdfText& text, const vt::Pattern* pattern)
{
    text.FillRect(rect_, gfx::Color::Rgb(theme_.ground));
    if (!pattern || rect_.w <= 0 || rect_.h <= 0)
        return;

    // the cursor line stays in the middle, as in the tracker
    const int visible = std::max(1, VisibleLines());
    const int middle = visible / 2;
    const int first = cursorLine - middle;
    const float cellW = cellH_ * 0.6f;
    const int columns = 10 + 3 * 14;
    const float width = columns * cellW;
    const float x0 = rect_.x + std::max(0.0f, (rect_.w - width) / 2);

    cells_.clear();
    for (int row = 0; row < visible; row++) {
        const int line = first + row;
        if (line < 0 || line >= pattern->Length)
            continue;
        const float y = rect_.y + row * cellH_;
        if (line == cursorLine)
            text.FillRect({rect_.x, y, rect_.w, cellH_}, gfx::Color::Rgb(theme_.cursorRow));
        else if (line == playLine)
            text.FillRect({rect_.x, y, rect_.w, cellH_}, gfx::Color::Rgb(theme_.playRow));
        else if (line % 4 == 0)
            text.FillRect({rect_.x, y, rect_.w, cellH_}, gfx::Color::Rgb(theme_.highlightRow));
        if (line == cursorLine)
            text.FillRect({x0 + cursorColumn * cellW, y, cellW, cellH_}, gfx::Color::Rgb(theme_.cursor));

        const std::string s = LineText(*pattern, line);
        for (int col = 0; col < static_cast<int>(s.size()); col++) {
            const char ch = s[static_cast<size_t>(col)];
            if (ch == ' ')
                continue;
            uint32_t colour = (ch == '.' || ch == '-') && col >= 3 ? theme_.dim : columnColour(col);
            if (ch == '|')
                colour = theme_.separator;
            cells_.push_back({col, row, static_cast<unsigned char>(ch), gfx::Color::Rgb(colour)});
        }
    }
    text.Cells(cells_.data(), static_cast<int>(cells_.size()), x0, rect_.y, cellW, cellH_);
}

} // namespace editor
