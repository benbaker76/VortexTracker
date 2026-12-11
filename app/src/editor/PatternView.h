// The pattern editor's picture: a vt::Pattern laid out as Vortex Tracker
// lays it out, drawn with MSDF text into the rectangle the Slint layout
// leaves for it.
//
//   LL|EEEE|NN|NNN SEOV CDPP|NNN SEOV CDPP|NNN SEOV CDPP
//
// line, envelope period, noise, then per channel: note, sample, envelope
// shape, ornament, volume, and the effect (command, delay, parameter).
#pragma once

#include "gfx/MsdfText.h"

#include <vt/Pattern.h>

#include <string>
#include <vector>

namespace editor {

struct PatternTheme {
    uint32_t ground = 0x101114;      // the editor's own background (the key is one step from it)
    uint32_t text = 0xc8ccd4;
    uint32_t dim = 0x5c6370;
    uint32_t lineNumbers = 0x7c818c;
    uint32_t highlightRow = 0x1b1d23; // every fourth line
    uint32_t cursorRow = 0x2a3140;
    uint32_t playRow = 0x3a2a1a;
    uint32_t cursor = 0x5e81ac;
    uint32_t note = 0xe5e9f0;
    uint32_t sample = 0x88c0d0;
    uint32_t ornament = 0xa3be8c;
    uint32_t volume = 0xebcb8b;
    uint32_t command = 0xd08770;
    uint32_t separator = 0x3b4252;
};

class PatternView {
public:
    // Where the editor is, in framebuffer pixels.
    void SetRect(const gfx::Rect& r) { rect_ = r; }
    const gfx::Rect& GetRect() const { return rect_; }
    void SetCellHeight(float pixels) { cellH_ = pixels; }
    float CellHeight() const { return cellH_; }
    void SetTheme(const PatternTheme& t) { theme_ = t; }
    const PatternTheme& Theme() const { return theme_; }

    // The cursor: line, and column in characters of the line text.
    int cursorLine = 0;
    int cursorColumn = 8;
    // The line being played, or -1.
    int playLine = -1;

    void Draw(gfx::MsdfText& text, const vt::Pattern* pattern);

    // The text of one line, as the tracker shows it.
    static std::string LineText(const vt::Pattern& pattern, int line);
    // How many lines fit.
    int VisibleLines() const;

private:
    uint32_t columnColour(int column) const;
    gfx::Rect rect_;
    float cellH_ = 18.0f;
    PatternTheme theme_;
    std::vector<gfx::MsdfText::Cell> cells_;
};

} // namespace editor
