// The sample editor's picture (port of the C# Samples.Redraw): one line per
// tick, as the tracker showed it, with the amplitude bars, the loop shown on
// the line numbers, selections, the speed highlight and the caret, drawn
// with MSDF text into the rectangle the Slint layout leaves for it. Also the
// test line under the sample/ornament editors.
//
//   LL|TNE +000^ +00(00)^ F^ ███████████████
//   0  3                     25 (bars, one per amplitude level)
//
// Hit testing turns a mouse event into the editor's character cell.
#pragma once

#include "editor/Input.h"
#include "editor/SamOrnCommon.h"
#include "gfx/MsdfText.h"

#include <string>
#include <vector>

namespace editor {

class SampleEditor;
class TestLine;

// The C# ThemeColor.SamOrn* entries.
struct SamOrnTheme {
    uint32_t background = 0x101114;     // SamOrnBackground
    uint32_t selBackground = 0x2a3140;  // SamOrnSelBackground: selection, loop marker
    uint32_t text = 0x7c818c;           // SamOrnText: outside the loop
    uint32_t selText = 0xe5e9f0;        // SamOrnSelText: inside the loop
    uint32_t lineNum = 0x5c6370;        // SamOrnLineNum
    uint32_t selLineNum = 0xebcb8b;     // SamOrnSelLineNum: loop line numbers, selected text
    uint32_t noise = 0x8f7fa8;          // SamNoise
    uint32_t selNoise = 0xb48ead;       // SamSelNoise
    uint32_t separators = 0x3b4252;     // SamOrnSeparators
    uint32_t tone = 0x6f8fa8;           // SamOrnTone
    uint32_t selTone = 0x88c0d0;        // SamOrnSelTone
    uint32_t highlBackground = 0x1b1d23;// HighlBackground: every speed'th line
    uint32_t cursor = 0x5e81ac;         // the caret
};

class SampleView {
public:
    void SetRect(const gfx::Rect& r) { rect_ = r; }
    const gfx::Rect& GetRect() const { return rect_; }
    void SetCellHeight(float pixels) { cellH_ = pixels; }
    float CellHeight() const { return cellH_; }
    float CellWidth() const { return cellW_ > 0 ? cellW_ : cellH_ * 0.6f; }
    void SetCellWidth(float pixels) { cellW_ = pixels; }
    void SetTheme(const SamOrnTheme& t) { theme_ = t; }
    const SamOrnTheme& Theme() const { return theme_; }

    // Lines that fit: the host gives it to the editor (editor.lineCount).
    int VisibleLines() const;
    // Characters across (line numbers, sample line, 16 bars).
    static constexpr int Columns = 41;
    // The width it wants, in pixels.
    float PreferredWidth() const { return (Columns + 1) * CellWidth(); }

    // `focused`: draw the caret.
    void Draw(gfx::MsdfText& text, const SampleEditor& editor, bool focused);

    // A mouse event (coordinates relative to the rect) in character cells.
    MouseCell HitTest(const MouseEvent& e) const;

private:
    gfx::Rect rect_;
    float cellH_ = 18.0f;
    float cellW_ = 0.0f;
    SamOrnTheme theme_;
    std::vector<gfx::MsdfText::Cell> cells_;
};

// The editors' character width over their line height (the font's), for
// the test lines; EditorHost sets it.
inline float g_testLineCharAspect = 0.6f;

// The test line (TestLine.Redraw), one line of cells at `rect`'s top left.
void DrawTestLine(gfx::MsdfText& text, const gfx::Rect& rect, float cellH, const TestLine& line, bool focused,
                  const SamOrnTheme& theme);
// The character column of a click on the test line drawn at `rect`.
int TestLineHitColumn(const MouseEvent& e, float cellH);

// A small triangle (the C# drew them with its "Arrows" font): the
// accumulation and volume-slide marks.
void DrawTriangle(gfx::MsdfText& text, float cx, float cy, float size, bool up, gfx::Color c);

} // namespace editor
