// The Samples and Ornaments tabs' thumbnail strips (C# SamplesGrid /
// OrnamentsGrid, ChildForm.cs:17797-18060): one cell a sample (1..V) or
// ornament (1..F), a little picture of it over a label, a red dot when the
// song uses it, the selected one's label highlighted. Painted as the
// original's CellPainting handlers painted them, pixel for pixel.
#pragma once

#include "gfx/MsdfText.h"

#include <array>

namespace vt {
class VTM;
}

namespace editor {

class StripView {
public:
    enum class Kind { Samples, Ornaments };

    explicit StripView(Kind kind) : kind_(kind) {}

    void SetRect(const gfx::Rect& r) { rect_ = r; }
    const gfx::Rect& GetRect() const { return rect_; }
    // framebuffer pixels per logical pixel: the original's sizes are logical
    void SetScale(float s) { scale_ = s; }
    void SetColors(uint32_t background, uint32_t selBackground)
    {
        background_ = background;
        selBackground_ = selBackground;
    }
    // The window theme's parts of it: the label band and scrollbar track
    // (SystemColors.Control), grid lines, label text, the scrollbar thumb.
    void SetChrome(uint32_t control, uint32_t gridLine, uint32_t labelText, uint32_t thumb)
    {
        control_ = control;
        gridLine_ = gridLine;
        labelText_ = labelText;
        thumb_ = thumb;
    }

    // `selected` 1..; `used[i]` whether the song uses sample/ornament i.
    void Draw(gfx::MsdfText& text, const vt::VTM* vtm, int selected, const std::array<bool, 32>& used);

    // The sample/ornament at x (relative to the rect), 0 if none.
    int HitTest(float x) const;
    // The wheel and the scrollbar.
    void Scroll(float cells);
    void ScrollTo(float x);  // a click on the scrollbar
    bool OnScrollbar(float y) const { return y >= cellsHeight(); }

private:
    float cellW() const { return (kind_ == Kind::Samples ? 24.0f : 27.0f) * scale_; }
    float cellsHeight() const { return 49.0f * scale_; }
    int count() const { return kind_ == Kind::Samples ? 31 : 31; }
    void clampScroll();

    Kind kind_;
    gfx::Rect rect_;
    float scale_ = 1.0f;
    float scroll_ = 0;  // pixels
    uint32_t background_ = 0x34444E;
    uint32_t selBackground_ = 0x526878;
    uint32_t control_ = 0xF0F0F0;
    uint32_t gridLine_ = 0xC0C0C0;
    uint32_t labelText_ = 0x000000;
    uint32_t thumb_ = 0xC1C1C1;
};

} // namespace editor
