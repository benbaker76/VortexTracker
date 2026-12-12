// The pattern editor's picture, drawn with MSDF text into the rectangle the
// Slint layout leaves for it, as the C# Tracks.DrawTracks drew it:
//
//   LL EEEE NN NNN SEOV CDPP NNN SEOV CDPP NNN SEOV CDPP
//
// line number, envelope period, noise, then per channel: note, sample,
// envelope shape, ornament, volume, and the command (number, delay,
// parameter), with 2-pixel separator bars between the column groups. The
// line under the editor's middle row is the "selected line"; every hlStep-th
// line is highlighted; the previous and next positions' patterns are shown
// greyed above and below (the "out" colours); the selection and the caret
// invert what they cover, as the C# shader did.
//
// Text comes from vt::VTModule::GetPatternLineString / GetOutPatternLineString,
// so it is the C#'s, with vt::Main's DecBaseLinesOn / DecBaseNoiseOn /
// EnvelopeAsNote.
#pragma once

#include "gfx/MsdfText.h"

#include <vt/Pattern.h>

#include <string>
#include <vector>

namespace editor {

class PatternEditor;

// The C# colour theme roles of the pattern editor (ColorThemes.cs ThemeColor
// Background..OutSeparators), plus the row of the player when it is not the
// selected line.
struct PatternTheme {
    uint32_t ground = 0x101114;            // Background (the colour key is one step from it)
    uint32_t selLineBackground = 0x2A3140;
    uint32_t highlBackground = 0x1B1D23;
    uint32_t outBackground = 0x0C0D10;
    uint32_t outHlBackground = 0x15161B;
    uint32_t text = 0x5C6370;
    uint32_t selLineText = 0xC8CCD4;
    uint32_t highlText = 0x6A7180;
    uint32_t outText = 0x3B4252;
    uint32_t lineNum = 0x7C818C;
    uint32_t selLineNum = 0xE5E9F0;
    uint32_t highlLineNum = 0xA0A6B2;
    uint32_t envelope = 0xB48EAD;
    uint32_t selEnvelope = 0xE5E9F0;
    uint32_t noise = 0xD08770;
    uint32_t selNoise = 0xE5E9F0;
    uint32_t note = 0xE5E9F0;
    uint32_t selNote = 0xFFFFFF;
    uint32_t noteParams = 0x88C0D0;
    uint32_t selNoteParams = 0xE5E9F0;
    uint32_t noteCommands = 0xEBCB8B;
    uint32_t selNoteCommands = 0xE5E9F0;
    uint32_t separators = 0x3B4252;
    uint32_t outSeparators = 0x262A33;
    uint32_t playRow = 0x3A2A1A;           // not in the C#: the player's line when the view does not follow it
    bool drawSeparators = true;            // C# !MainForm.DisableSeparators

    // The C#'s built-in themes (ColorThemes.DefaultColorThemes: "Default",
    // "Classic Vortex 1.0", "MmcM", "n1k-o", ...). Unknown names give the
    // first, "Default" (white ground).
    static PatternTheme FromVT(const std::string& name);
    static std::vector<std::string> VTThemeNames();
};

class PatternView {
public:
    // Where the editor is, in framebuffer pixels.
    void SetRect(const gfx::Rect& r) { rect_ = r; }
    const gfx::Rect& GetRect() const { return rect_; }
    void SetCellHeight(float pixels) { cellH_ = pixels; }
    float CellHeight() const { return cellH_; }
    float CellWidth() const { return cellW_ > 0 ? cellW_ : cellH_ * 0.6f; }
    void SetCellWidth(float pixels) { cellW_ = pixels; }
    void SetTheme(const PatternTheme& t) { theme_ = t; }
    const PatternTheme& Theme() const { return theme_; }

    // C# Tracks.FitNumberOfLines: the rows drawn, height / line height + 1
    // (the last one may be cut). Give it to PatternEditor::SetVisibleLines.
    int VisibleLines() const;
    // The pattern area's characters across (C# PatternCharCount: 52, 53 with
    // decimal line numbers) and its left edge in pixels.
    static int PatternCharCount();
    float PatternLeft() const;

    // Draws the editor's current chip (or `chip`): its shown pattern with the
    // cursor, selection and highlights, the neighbouring positions' lines.
    // `playLine`: the player's line in the shown pattern, -1 none (drawn only
    // when it is not the selected line). `caretOn` blinks the caret (C#: 500 ms).
    // C# Tracks.DrawBars (while the song plays): the chip's spectrum (42
    // bands, rainbow, half transparent) and the three channels' VU bars
    // over the upper half of the tracks. Levels 0..1.
    void DrawBars(gfx::MsdfText& text, const PatternEditor& editor, const float* spectrum, int bands,
                  const float* vu);
    // Options' Visualizations tab
    struct BarsOptions {
        bool spectrum = true;
        bool vu = true;
        float opacity = 0.5f;     // the spectrum's (the original's half transparent)
        bool fullHeight = false;  // all of the tracks above the cursor line, not the upper half
        bool themeColour = false; // the theme's note parameter colour, not the rainbow
    };
    void SetBars(const BarsOptions& b) { bars_ = b; }
    const BarsOptions& Bars() const { return bars_; }
    void Draw(gfx::MsdfText& text, const PatternEditor& editor, int chip = -1, int playLine = -1,
              bool caretOn = true);

    // Pixel (relative to the rect's top-left, framebuffer pixels) to the
    // editor's cell: col counted from the first envelope digit (the C#
    // CursorX space; negative over the line numbers), row from the top row.
    // Pass them to PatternEditor::OnMouse.
    void HitTest(float x, float y, int& col, int& row) const;

    // ---- The shell's first interface, kept for main.cpp until it drives a
    // PatternEditor: a bare pattern with a cursor line (centred) and column
    // (in characters of LineText).
    int cursorLine = 0;
    int cursorColumn = 8;
    int playLine = -1;
    void Draw(gfx::MsdfText& text, const vt::Pattern* pattern);
    // The text of one line with line number and separators.
    static std::string LineText(const vt::Pattern& pattern, int line);

private:
    BarsOptions bars_;
    struct Frame;  // what one Draw needs
    void drawFrame(gfx::MsdfText& text, const Frame& f);

    gfx::Rect rect_;
    float cellH_ = 18.0f;
    float cellW_ = 0.0f;
    PatternTheme theme_;
    std::vector<gfx::MsdfText::Cell> cells_;
};

} // namespace editor
