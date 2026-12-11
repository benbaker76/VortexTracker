// The ornament editor's model (port of the C# Ornaments control,
// Ornaments.cs, and the ornament parts of ChildForm.cs): the offsets laid out
// in `columnCount` columns of `rows` lines, cursor, selection, typing,
// length/loop, clipboard (incl. pasting a pattern track as an ornament),
// undo/redo, .vto files and the ornament test line. No UI (OrnamentView
// draws it).
//
// A column is charCount characters: two (three with decimal line numbers)
// for the line number, a separator, then the offset "+00 " (or the note
// with "tone shift as note"). cursorX is always columnIndex * charCount.
#pragma once

#include "editor/Input.h"
#include "editor/SamOrnCommon.h"
#include "editor/TestLine.h"

#include <vt/Ornament.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vt {
class VTM;
}

namespace editor {

bool SameOrnament(const vt::Ornament& a, const vt::Ornament& b);

class OrnamentEditor {
public:
    OrnamentEditor();

    void SetModule(vt::VTM* vtm);
    vt::VTM* Module() const { return vtm_; }
    // C# ChangeOrnament (1..31; 0 is ignored).
    SamOrnRequests SetOrnamentIndex(int index);
    int OrnamentIndex() const { return ornamentIndex_; }
    vt::Ornament* ShownOrnament() const;  // null while not in the module

    // --- options / layout ----------------------------------------------
    bool toneShiftAsNote = false;  // MainForm.OrnToneShiftAsNote
    bool highlightSpeed = false;
    int octave = 4;                // OrnamentOctaveNum
    int columnCount = 4;           // MainForm.OrnColumnCount
    int rows = 16;                 // NRaw: lines per column (OrnamentView::VisibleRows)
    // Characters per column and the line numbers' extra width (vt::Main::DecBaseLinesOn).
    int CharCount() const;
    int XShift() const;
    int LineCount() const { return columnCount * Rows(); }
    int Rows() const;

    // --- state -----------------------------------------------------------
    int cursorX = 0;   // columnIndex * CharCount()
    int cursorY = 0;
    int shownFrom = 0;
    int inputNumber = 0;
    bool isSelecting = false;
    int selectionStart = 0;
    int selectionEnd = 0;
    bool isLineTesting = false;
    TestLine testLine{false};  // ReservedPattern line 0

    int CurrentLine() const { return shownFrom + cursorY + (cursorX / CharCount()) * Rows(); }

    // --- input -----------------------------------------------------------
    SamOrnRequests KeyDown(const KeyEvent& e);  // also Ctrl+C/X/V/Z/Y
    SamOrnRequests KeyUp(const KeyEvent& e);
    SamOrnRequests Mouse(const MouseCell& m);
    SamOrnRequests TestLineKeyDown(const KeyEvent& e);
    SamOrnRequests TestLineKeyUp(const KeyEvent& e);
    SamOrnRequests TestLineClick(int col, const Modifiers& mods);

    // --- commands ------------------------------------------------------
    SamOrnRequests Copy();        // the selection, or the line under the cursor
    SamOrnRequests CopyAll();
    SamOrnRequests Cut();         // Edit > Cut (C#: copies, sets the length to 1, clears the selection)
    SamOrnRequests Paste();       // at the cursor (an ornament, or a pattern track's notes)
    SamOrnRequests PasteWhole();  // the Paste button: clear, then paste
    SamOrnRequests Clear();
    SamOrnRequests SetLength(int length);  // 1..255
    SamOrnRequests SetLoop(int loop);
    SamOrnRequests SetToneShiftAsNote(bool on);
    SamOrnRequests SetOctave(int octave);
    // A plugin's ornament, as one undo step when undoable.
    SamOrnRequests Replace(int index, const vt::Ornament& value, bool undoable);
    // The ornaments grid's menu "Cut" (C# CutOrnament1_Click): copy the whole
    // ornament, then clear it (Cut above is the Edit menu's).
    SamOrnRequests CutAll();
    // C# ChildForm.SwapOrnaments (the ornaments grid's menu, "Swap Ornaments
    // a<>b"): ornaments a and b (1..31) change places, and so do their
    // numbers in every pattern of the module (all 256 lines; the C# only
    // the lines within each pattern's length). One undo step (C#
    // AddUndo(SwapOrnaments)). The pattern view must be redrawn too.
    SamOrnRequests Swap(int a, int b);
    // SwapOrnaments1_Click: the copied ornament with the shown one; resets
    // copiedOrnament.
    SamOrnRequests SwapWithCopied();
    // C# PackOrnaments1_Click ("Pack Ornaments"): the ornaments move down
    // over the empty ones (VTModule::IsOrnamentEmpty) by swaps; the patterns
    // follow. One undo step (the C#: one per swap). Resets copiedOrnament.
    SamOrnRequests Pack();
    // C# Ornaments.CopiedOrnament: the ornament shown when Copy / Copy all /
    // Cut last took it (or a part), -1 none. The grid's menu item reads
    // "Swap Ornaments <copied><><shown>" and is enabled while copiedOrnament
    // >= 0 and != OrnamentIndex(); otherwise "Swap Ornaments ...", disabled.
    // (The C# never set it, so the item was always disabled.)
    int copiedOrnament = -1;

    SamOrnRequests Undo();
    SamOrnRequests Redo();
    bool CanUndo() const { return undoPos_ > 0; }
    bool CanRedo() const { return undoPos_ < undo_.size(); }
    void ClearUndo();
    SamOrnRequests Preview();
    SamOrnRequests MidiNoteOn(int note);
    SamOrnRequests MidiNoteOff(int note);

    // C# Ornaments.SetNote: line's offset = note - the test line's note.
    void SetNote(int note, int line, bool calcOctave);

    // --- files -----------------------------------------------------------
    bool LoadFile(const std::string& path, std::string& error, SamOrnRequests* requests = nullptr, int index = -1);
    SamOrnRequests PreviewFile(const std::string& path, std::string& error);
    bool SaveFile(const std::string& path, std::string& error) const;
    static std::string FormatVto(const vt::Ornament* ornament);
    static bool ParseVto(const std::string& text, vt::Ornament& ornament);

private:
    struct Cursor {
        int x = 0, y = 0, shownFrom = 0;
    };
    struct UndoEntry {
        int index = 1;
        vt::Ornament before, after;
        Cursor cursorBefore, cursorAfter;
        std::vector<std::pair<int, int>> swaps;  // Swap / Pack: these swaps, in order (undo: reversed)
    };

    vt::Ornament& validate();
    void begin();
    void commit(SamOrnRequests& r);
    void restore(const vt::Ornament& o, const Cursor& c, int index, SamOrnRequests& r);
    void selectionOff(SamOrnRequests& r);
    SamOrnRequests keyDown(const KeyEvent& e);
    void stepValue(int line, int delta);
    void moveDown();
    void moveUp();
    void toggleSign(int mode, SamOrnRequests& r);
    void copyToBuffer(bool all, SamOrnRequests& r);
    void pasteFromBuffer(SamOrnRequests& r);
    void pastePattern(SamOrnRequests& r);
    void clearShown();
    void clearSelection(SamOrnRequests& r);
    bool validCell(int col, int row) const;

    void swapSlots(int a, int b);  // the swap itself, patterns included
    void pushSwaps(std::vector<std::pair<int, int>> swaps, SamOrnRequests& r);
    void replaySwaps(const UndoEntry& u, bool undo, SamOrnRequests& r);

    vt::VTM* vtm_ = nullptr;
    int ornamentIndex_ = 1;

    // mouse
    bool leftDown_ = false, rightDown_ = false;
    bool leftMouse_ = false, rightMouse_ = false, loopStarted_ = false;
    int clickStartLine_ = 0;
    float clickMouseY_ = 0;
    bool dragUndo_ = false;

    // Shift+note with "tone shift as note": the sample test line is borrowed
    bool borrowedSampleLine_ = false;
    vt::ChannelLine savedSampleTestLine_;
    std::string borrowKey_;

    int currentMidiNote_ = -1;

    std::vector<UndoEntry> undo_;
    size_t undoPos_ = 0;
    std::optional<vt::Ornament> snap_;
    Cursor snapCursor_;
    int snapIndex_ = 1;
};

} // namespace editor
