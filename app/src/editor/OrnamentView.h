// The ornament editor's picture (port of the C# Ornaments.Redraw): the
// offsets in columns of `rows` lines, the loop marked on the line numbers,
// selection, speed highlight and caret, drawn with MSDF text.
//
//   LL|+00 LL|+00 LL|+00 LL|+00
#pragma once

#include "editor/SampleView.h"  // SamOrnTheme, DrawTestLine
#include "gfx/MsdfText.h"

#include <vector>

namespace editor {

class OrnamentEditor;

class OrnamentView {
public:
    void SetRect(const gfx::Rect& r) { rect_ = r; }
    const gfx::Rect& GetRect() const { return rect_; }
    void SetCellHeight(float pixels) { cellH_ = pixels; }
    float CellHeight() const { return cellH_; }
    float CellWidth() const { return cellW_ > 0 ? cellW_ : cellH_ * 0.6f; }
    void SetCellWidth(float pixels) { cellW_ = pixels; }
    void SetTheme(const SamOrnTheme& t) { theme_ = t; }
    const SamOrnTheme& Theme() const { return theme_; }

    // Lines per column that fit: the host gives it to the editor (editor.rows).
    int VisibleRows() const;
    // The width it wants for `columns` columns.
    float PreferredWidth(int columns, int charCount) const { return columns * charCount * CellWidth(); }

    void Draw(gfx::MsdfText& text, const OrnamentEditor& editor, bool focused);
    MouseCell HitTest(const MouseEvent& e) const;

private:
    gfx::Rect rect_;
    float cellH_ = 18.0f;
    float cellW_ = 0.0f;
    SamOrnTheme theme_;
    std::vector<gfx::MsdfText::Cell> cells_;
};

} // namespace editor
