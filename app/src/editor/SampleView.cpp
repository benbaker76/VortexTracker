#include "editor/SampleView.h"

#include "editor/SampleEditor.h"
#include "editor/TestLine.h"

#include <vt/Main.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace editor {

namespace {

const std::array<uint16_t, 96>& NoteTableFor(vt::NoteTableType t)
{
    using vt::VTModule;
    switch (t) {
    case vt::NoteTableType::ProTracker: return VTModule::PT3NoteTable_PT;
    case vt::NoteTableType::SoundTracker: return VTModule::PT3NoteTable_ST;
    case vt::NoteTableType::ASM: return VTModule::PT3NoteTable_ASM;
    case vt::NoteTableType::Real: return VTModule::PT3NoteTable_Real;
    case vt::NoteTableType::Natural: return VTModule::PT3NoteTable_Natural;
    default: return VTModule::CustomNoteTable;
    }
}

// Samples.FindNote: the note a line sounds, "=C-4" when exact, "<C#4" /
// ">C#4" for the nearest (the tone is above/below it).
struct NoteFinder {
    const std::array<uint16_t, 96>* table = nullptr;
    int baseNote = 0;
    uint16_t baseFreq = 0, freqAccum = 0, prevLineFreq = 0;
    std::string prevNoteStr;

    std::string Find(const vt::SampleTick& t)
    {
        const uint16_t lineFreq = static_cast<uint16_t>(baseFreq + t.AddToTone + freqAccum);
        if (t.Ton_Accumulation)
            freqAccum = static_cast<uint16_t>(freqAccum + t.AddToTone);
        if (lineFreq == baseFreq) {
            prevLineFreq = lineFreq;
            prevNoteStr = "=" + vt::VTModule::NoteToStr(baseNote);
            return prevNoteStr;
        }
        if (lineFreq == prevLineFreq) {
            if (prevNoteStr.empty())
                prevNoteStr = "=" + vt::VTModule::NoteToStr(baseNote);
            return prevNoteStr;
        }
        int nearest = -1;
        int best = 0xFFFF;
        char sign = '=';
        for (int note = static_cast<int>(table->size()) - 1; note >= 0; note--) {
            const uint16_t f = (*table)[static_cast<size_t>(note)];
            if (f == lineFreq)
                return "=" + vt::VTModule::NoteToStr(note);
            const int d = std::abs(static_cast<int>(lineFreq) - static_cast<int>(f));
            if (d < best) {
                best = d;
                nearest = note;
                sign = lineFreq > f ? '<' : '>';
            }
        }
        prevNoteStr = std::string(1, sign) + vt::VTModule::NoteToStr(nearest);
        prevLineFreq = lineFreq;
        return prevNoteStr;
    }
};

bool TickEmpty(const vt::SampleTick& t)
{
    return t.AddToTone == 0 && t.Amplitude == 0 && t.Add_to_Envelope_or_Noise == 0 && !t.Ton_Accumulation &&
           !t.Amplitude_Sliding && !t.Envelope_Enabled && !t.Envelope_or_Noise_Accumulation && !t.Mixer_Ton &&
           !t.Mixer_Noise;
}

} // namespace

void DrawTriangle(gfx::MsdfText& text, float cx, float cy, float size, bool up, gfx::Color c)
{
    const int steps = std::max(2, static_cast<int>(size / 2));
    const float h = size * 0.6f;
    const float stepH = h / steps;
    for (int i = 0; i < steps; i++) {
        // row i from the apex
        const float w = size * (i + 1) / steps;
        const float y = up ? cy - h / 2 + i * stepH : cy + h / 2 - (i + 1) * stepH;
        text.FillRect({cx - w / 2, y, w, stepH + 0.5f}, c);
    }
}

int SampleView::VisibleLines() const
{
    return cellH_ > 0 ? std::clamp(static_cast<int>(rect_.h / cellH_), 1, vt::MaxSampleLength) : 1;
}

MouseCell SampleView::HitTest(const MouseEvent& e) const
{
    MouseCell m;
    m.type = e.type;
    m.button = e.button;
    m.mods = e.mods;
    m.wheelDelta = e.wheelDelta;
    const float cw = CellWidth();
    const float pad = cw * 0.5f;
    m.col = static_cast<int>(std::floor((e.x - pad) / cw));
    m.row = static_cast<int>(std::floor(e.y / cellH_));
    m.y = e.y;
    return m;
}

void SampleView::Draw(gfx::MsdfText& text, const SampleEditor& ed, bool focused)
{
    using gfx::Color;
    text.FillRect(rect_, Color::Rgb(theme_.background));
    const vt::VTM* vtm = ed.Module();
    if (!vtm || rect_.w <= 0 || rect_.h <= 0)
        return;

    const vt::Sample empty;
    const vt::Sample* shown = ed.ShownSample();
    const vt::Sample& s = shown ? *shown : empty;
    const int length = s.Length, loop = s.Loop;
    const float cw = CellWidth(), ch = cellH_;
    const float x0 = rect_.x + cw * 0.5f, y0 = rect_.y;
    const auto cellRect = [&](int col, int row, int w) {
        return gfx::Rect{x0 + col * cw, y0 + row * ch, w * cw, ch};
    };

    int lastDataLine = 0;
    for (int i = vt::MaxSampleLength - 1; i >= length; i--)
        if (!TickEmpty(s.Ticks[static_cast<size_t>(i)])) {
            lastDataLine = i;
            break;
        }
    if (lastDataLine < length - 1)
        lastDataLine = length - 1;

    NoteFinder finder;
    const int baseNote = vtm->ReservedPattern.Lines[1].Channel[0].Note;
    const bool notes = ed.toneShiftAsNote && baseNote >= 0 && baseNote < 96;
    if (notes) {
        finder.table = &NoteTableFor(vtm->NoteTable);
        finder.baseNote = baseNote;
        finder.baseFreq = static_cast<uint16_t>(vt::VTModule::GetNoteFreq(vtm->NoteTable, baseNote));
        // (C# started accumulating at the first line shown)
        for (int i = 0; i < ed.shownFrom && i <= lastDataLine; i++)
            finder.Find(s.Ticks[static_cast<size_t>(i)]);
    }

    cells_.clear();
    const auto put = [&](int col, int row, const std::string& str, uint32_t colour) {
        for (size_t i = 0; i < str.size(); i++)
            if (str[i] != ' ')
                cells_.push_back({col + static_cast<int>(i), row, static_cast<unsigned char>(str[i]), Color::Rgb(colour)});
    };

    const int lines = std::min(VisibleLines(), ed.Lines());
    int drawn = 0;
    for (int row = 0; row < lines; row++) {
        const int line = ed.shownFrom + row;
        if (line >= vt::MaxSampleLength)
            break;
        drawn = row + 1;
        const vt::SampleTick& t = s.Ticks[static_cast<size_t>(line)];

        const bool inLoop = !(line < loop || line >= length);  // C# "SelectionLine"
        uint32_t bg = theme_.background;
        uint32_t fg = inLoop ? theme_.selText : theme_.text;
        const bool selection = ed.isSelecting && line >= ed.selectionStart && line <= ed.selectionEnd;
        bool highlight = false;
        if (selection) {
            bg = theme_.selBackground;
            fg = theme_.selLineNum;
        } else if (ed.highlightSpeed && vtm->InitialDelay != 0 && line % vtm->InitialDelay == 0 && line < length) {
            highlight = true;
            bg = theme_.highlBackground;
            fg = theme_.selText;
        }

        // the line, its ground behind the text
        const std::string samStr = vt::VTModule::GetSampleStringForRedraw(t);
        if (bg != theme_.background)
            text.FillRect(cellRect(3, row, static_cast<int>(samStr.size())), Color::Rgb(bg));
        // column selection: these cells in the selection colours
        const uint32_t csBg = theme_.selBackground, csFg = theme_.selLineNum;
        const int colOf[21] = {1, 2, 3, 0, 4, 4, 4, 4, 4, 0, 5, 5, 5, 5, 5, 5, 5, 5, 0, 6, 6};
        std::string body = samStr.substr(0, 21);
        for (int i = 0; i < 21; i++) {
            const bool cs = colOf[i] && ed.IsColSelected(colOf[i], line);
            if (cs)
                text.FillRect(cellRect(3 + i, row, 1), Color::Rgb(csBg));
        }
        if (ed.IsColSelected(6, line))
            text.FillRect(cellRect(25, row, 16), Color::Rgb(csBg));

        if (focused && row == ed.cursorY && !ed.isSelecting && !ed.isColSelecting)
            text.FillRect(cellRect(3 + ed.cursorX, row, ed.CaretWidth()), Color::Rgb(theme_.cursor));

        // masks, signs, brackets in the line's colour; the values in theirs
        const bool toneSel = selection || ed.IsColSelected(4, line);
        const bool noiseSel = selection || ed.IsColSelected(5, line);
        const uint32_t toneFg = toneSel ? theme_.selLineNum : highlight ? theme_.selText
                                                         : inLoop  ? theme_.selTone
                                                                   : theme_.tone;
        const uint32_t noiseFg = noiseSel ? theme_.selLineNum : highlight ? theme_.selText
                                                           : inLoop    ? theme_.selNoise
                                                                       : theme_.noise;
        for (int i = 0; i < 21; i++) {
            const char c = body[static_cast<size_t>(i)];
            if (c == ' ')
                continue;
            uint32_t colour = colOf[i] && ed.IsColSelected(colOf[i], line) ? csFg : fg;
            if (i >= 5 && i <= 7)
                colour = toneFg;
            else if (i == 11 || i == 12 || i == 14 || i == 15)
                colour = noiseFg;
            else if (i == 8 || i == 17 || i == 20)
                continue;  // the accumulation marks are drawn below
            if (notes && i >= 4 && i <= 7)
                continue;  // drawn as a note below
            cells_.push_back({3 + i, row, static_cast<unsigned char>(c), Color::Rgb(colour)});
        }
        // accumulation '.' when off (GetSampleStringForRedraw leaves a space when on)
        if (!t.Ton_Accumulation)
            put(3 + 8, row, ".", ed.IsColSelected(4, line) ? csFg : fg);
        if (!t.Envelope_or_Noise_Accumulation)
            put(3 + 17, row, ".", ed.IsColSelected(5, line) ? csFg : fg);
        if (!t.Amplitude_Sliding)
            put(3 + 20, row, ".", ed.IsColSelected(6, line) ? csFg : fg);

        if (notes) {
            std::string n = line > lastDataLine ? "+000" : finder.Find(t);
            if (n.size() < 4)
                n += std::string(4 - n.size(), ' ');
            put(3 + 5, row, n.substr(1, 3), toneFg);
            const uint32_t signFg = (highlight || selection) ? toneFg : inLoop ? theme_.selText : theme_.text;
            put(3 + 4, row, n.substr(0, 1), signFg);
        }

        const float cy = y0 + row * ch + ch / 2;
        const float tri = cw * 0.7f;
        if (t.Ton_Accumulation)
            DrawTriangle(text, x0 + (3 + 8) * cw + cw / 2, cy, tri, true,
                         Color::Rgb(ed.IsColSelected(4, line) || selection ? theme_.selLineNum : theme_.text));
        if (t.Envelope_or_Noise_Accumulation)
            DrawTriangle(text, x0 + (3 + 17) * cw + cw / 2, cy, tri, true,
                         Color::Rgb(selection ? theme_.selLineNum : theme_.text));
        if (t.Amplitude_Sliding) {
            const uint32_t c = (selection || ed.IsColSelected(6, line)) ? theme_.selLineNum
                               : highlight                             ? theme_.selText
                               : inLoop                                ? theme_.selText
                                                                       : theme_.text;
            DrawTriangle(text, x0 + (3 + 20) * cw + cw / 2, cy, tri, t.Amplitude_Slide_Up, Color::Rgb(c));
        }

        // the amplitude bars
        const uint32_t barColour = highlight                               ? theme_.selText
                                   : (selection || ed.IsColSelected(6, line)) ? theme_.selLineNum
                                   : inLoop                                  ? theme_.selText
                                                                             : theme_.text;
        for (int i = 0; i < t.Amplitude; i++) {
            const float x = x0 + (25 + i) * cw;
            text.FillRect({x, y0 + row * ch + 2, cw - 2, ch - 3}, Color::Rgb(barColour));
        }

        // line numbers; the loop is marked behind them
        if (inLoop)
            text.FillRect({x0 - cw * 0.5f, y0 + row * ch, cw * 2.5f, ch}, Color::Rgb(theme_.selBackground));
        char num[8];
        std::snprintf(num, sizeof num, vt::Main::DecBaseLinesOn ? "%02d" : "%02X",
                      vt::Main::DecBaseLinesOn ? line % 100 : line);
        put(0, row, num, inLoop ? theme_.selLineNum : theme_.lineNum);
    }

    // the separator
    text.FillRect({x0 + 2.5f * cw - 1, y0, 2, drawn * ch}, Color::Rgb(theme_.separators));

    text.Cells(cells_.data(), static_cast<int>(cells_.size()), x0, y0, cw, ch);
}

void DrawTestLine(gfx::MsdfText& text, const gfx::Rect& rect, float cellH, const TestLine& line, bool focused,
                  const SamOrnTheme& theme)
{
    const float cw = cellH * g_testLineCharAspect;
    text.FillRect(rect, gfx::Color::Rgb(theme.background));
    if (focused)
        text.FillRect({rect.x + line.cursorX * cw, rect.y, line.CaretWidth() * cw, cellH},
                      gfx::Color::Rgb(theme.cursor));
    const std::string s = line.Text();
    std::vector<gfx::MsdfText::Cell> cells;
    for (size_t i = 0; i < s.size(); i++) {
        const char c = s[i];
        if (c == ' ')
            continue;
        const uint32_t colour = (c == '.' || c == '|' || c == '-') ? theme.text : theme.selText;
        cells.push_back({static_cast<int>(i), 0, static_cast<unsigned char>(c), gfx::Color::Rgb(colour)});
    }
    text.Cells(cells.data(), static_cast<int>(cells.size()), rect.x, rect.y, cw, cellH);
}

int TestLineHitColumn(const MouseEvent& e, float cellH)
{
    return static_cast<int>(std::floor(e.x / (cellH * g_testLineCharAspect)));
}

} // namespace editor
