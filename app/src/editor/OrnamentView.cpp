#include "editor/OrnamentView.h"

#include "editor/OrnamentEditor.h"

#include <vt/Main.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace editor {

int OrnamentView::VisibleRows() const
{
    return cellH_ > 0 ? std::max(1, static_cast<int>(rect_.h / cellH_)) : 1;
}

MouseCell OrnamentView::HitTest(const MouseEvent& e) const
{
    MouseCell m;
    m.type = e.type;
    m.button = e.button;
    m.mods = e.mods;
    m.wheelDelta = e.wheelDelta;
    m.col = static_cast<int>(std::floor(e.x / CellWidth()));
    m.row = static_cast<int>(std::floor(e.y / cellH_));
    m.y = e.y;
    return m;
}

void OrnamentView::Draw(gfx::MsdfText& text, const OrnamentEditor& ed, bool focused)
{
    using gfx::Color;
    text.FillRect(rect_, Color::Rgb(theme_.background));
    const vt::VTM* vtm = ed.Module();
    if (!vtm || rect_.w <= 0 || rect_.h <= 0)
        return;

    vt::Ornament empty;
    empty.Length = 1;
    const vt::Ornament* shown = ed.ShownOrnament();
    const vt::Ornament& o = shown ? *shown : empty;
    const int cc = ed.CharCount(), xs = ed.XShift(), rows = ed.Rows();
    const float cw = CellWidth(), ch = cellH_;
    const float x0 = rect_.x, y0 = rect_.y;
    const int baseNote = vtm->ReservedPattern.Lines[0].Channel[0].Note;
    const bool notes = ed.toneShiftAsNote && baseNote >= 0;

    int lastDataLine = 0;
    for (int i = vt::MaxOrnamentLength - 1; i >= o.Length; i--)
        if (o.Offsets[static_cast<size_t>(i)] != 0) {  // (C#: > 0)
            lastDataLine = i;
            break;
        }
    if (lastDataLine < o.Length - 1)
        lastDataLine = o.Length - 1;

    cells_.clear();
    const auto put = [&](int col, int row, const std::string& str, uint32_t colour) {
        for (size_t i = 0; i < str.size(); i++)
            if (str[i] != ' ')
                cells_.push_back({col + static_cast<int>(i), row, static_cast<unsigned char>(str[i]), Color::Rgb(colour)});
    };

    for (int k = 0; k < ed.LineCount(); k++) {
        const int line = ed.shownFrom + k;
        if (line >= vt::MaxOrnamentLength)
            break;
        const int column = k / rows, row = k % rows;
        const int x = column * cc;
        if ((x + cc) * cw > rect_.w + cw)
            break;

        const bool inLoop = line < o.Length && line >= o.Loop;
        uint32_t fg = inLoop ? theme_.selTone : theme_.tone;
        uint32_t bg = theme_.background;
        const bool selection = ed.isSelecting && line <= ed.selectionEnd && line >= ed.selectionStart;
        if (selection) {
            bg = theme_.selBackground;
            fg = theme_.selLineNum;
        } else if (ed.highlightSpeed && vtm->InitialDelay != 0 && line % vtm->InitialDelay == 0 && line < o.Length) {
            bg = theme_.highlBackground;
            fg = theme_.selText;
        }

        const int v = o.Offsets[static_cast<size_t>(line)];
        char buf[16];
        std::string s;
        if (notes) {
            if (line > lastDataLine)
                s = "+00 ";
            else if (v > 91)
                s = "C-1";
            else
                s = vt::VTModule::NoteToStr(baseNote + v) + " ";
        } else {
            std::snprintf(buf, sizeof buf, v >= 0 ? "+%02d " : "-%02d ", v >= 0 ? v : -v);
            s = buf;
        }

        const int vx = x + 3 + xs;
        if (bg != theme_.background)
            text.FillRect({x0 + vx * cw, y0 + row * ch, 4 * cw, ch}, Color::Rgb(bg));
        if (focused && !ed.isSelecting && ed.cursorX == x && ed.cursorY == row)
            text.FillRect({x0 + vx * cw, y0 + row * ch, 3 * cw, ch}, Color::Rgb(theme_.cursor));
        put(vx, row, s, fg);

        if (inLoop)
            text.FillRect({x0 + x * cw, y0 + row * ch, (2.5f + xs) * cw, ch}, Color::Rgb(theme_.selBackground));
        std::snprintf(buf, sizeof buf, vt::Main::DecBaseLinesOn ? "%03d" : "%02X", line);
        put(x, row, buf, inLoop ? theme_.selLineNum : theme_.lineNum);
    }

    for (int i = 0; i < ed.columnCount; i++) {
        const float sx = x0 + (i * cc + 2.5f + xs) * cw - 1;
        if (sx > rect_.x + rect_.w)
            break;
        text.FillRect({sx, y0, 2, rows * ch}, Color::Rgb(theme_.separators));
    }

    text.Cells(cells_.data(), static_cast<int>(cells_.size()), x0, y0, cw, ch);
}

} // namespace editor
