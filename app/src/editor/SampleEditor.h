// The sample editor's model: cursor, selections, field editing, length and
// loop, toggles, the clipboard (incl. pasting an ornament or a pattern track
// as a sample), undo/redo, .vts files, and the sample test line. A port of
// the C# Samples control (Samples.cs) and the sample parts of ChildForm.cs;
// no UI (SampleView draws it).
//
// A sample line as the editor shows it (cursorX is the index in this text;
// the view draws it after two line-number characters and a separator):
//
//   TNE +000. +00(00). F.  ||||||||||||||||
//   012 45678 01234567 90  amplitude bars (one per level, from column 22)
//            1         2
//
//   0 T mask, 1 N mask, 2 E mask, 4 tone sign, 5..7 tone shift (hex), 8 tone
//   accumulation, 10 noise/envelope sign, 11..12 relative noise/envelope
//   shift, 14..15 absolute noise, 17 noise accumulation, 19 volume, 20
//   volume slide.
#pragma once

#include "editor/Input.h"
#include "editor/SamOrnCommon.h"
#include "editor/TestLine.h"

#include <vt/Sample.h>

#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vt {
class VTM;
}

namespace editor {

class SampleEditor {
public:
    SampleEditor();

    // The module and the sample shown (1..31). SetSampleIndex is C#
    // ChangeSample: the cursor goes home and both test lines take the
    // sample number.
    void SetModule(vt::VTM* vtm);
    vt::VTM* Module() const { return vtm_; }
    SamOrnRequests SetSampleIndex(int index);
    int SampleIndex() const { return sampleIndex_; }
    // The shown sample, or null while it is not in the module (an empty
    // sample is drawn; editing creates it, as C# ValidateSample2 did).
    vt::Sample* ShownSample() const;

    // --- options -------------------------------------------------------
    bool toneShiftAsNote = false;  // MainForm.SamToneShiftAsNote: tone column shows/takes notes
    // The "recalculate tones" toggle of the original: a new test-line note
    // shifts every tone so the sample keeps its pitch (C# RecalcBaseNote;
    // the C# port lost its guard and always did it).
    bool recalcTones = false;
    bool highlightSpeed = false;   // MainForm.HighlightSpeedOn: highlight every speed'th line
    int octave = 4;                // SampleOctaveNum: the octave notes are typed in (1..8)
    int lineCount = 16;            // lines that fit (SampleView::VisibleLines; at most 64)

    // --- state (read by the view) --------------------------------------
    int cursorX = 0;
    int cursorY = 0;               // row on screen
    int shownFrom = 0;             // first line shown
    int inputNumber = 0;           // the number being typed (InputSNumber)
    bool isSelecting = false;      // whole lines selectionStart..selectionEnd
    int selectionStart = 0;
    int selectionEnd = 0;
    bool isColSelecting = false;   // a block of columns (see SampleColumnCopy)
    struct ColumnSelection {
        int fromColumn = 0, toColumn = 0, fromLine = 0, toLine = 0, startColumn = 0, startLine = 0;
    } colSel;
    bool isLineTesting = false;    // a note is sounding from Shift+note / MIDI
    TestLine testLine{true};       // ReservedPattern line 1

    int CurrentLine() const { return shownFrom + cursorY; }
    int Lines() const;             // lineCount clamped to 1..64
    // Is column block `col` (1..6) of `line` in the column selection?
    bool IsColSelected(int col, int line) const;
    // The caret's width in characters (3 on the tone, 2 on the noise values).
    int CaretWidth() const;
    // ChildForm.DetectSampleColumn: cursor column -> column block 1..6 (0 none).
    static int DetectSampleColumn(int x);

    // --- input ---------------------------------------------------------
    // Keys while the editor has the focus. Ctrl+C / Ctrl+V / Ctrl+Z /
    // Ctrl+Y (Ctrl+Shift+Z) are handled here too (the C# Edit menu's
    // shortcuts acted on the focused editor).
    SamOrnRequests KeyDown(const KeyEvent& e);
    SamOrnRequests KeyUp(const KeyEvent& e);
    // Mouse in the editor (SampleView::HitTest makes the cell).
    SamOrnRequests Mouse(const MouseCell& m);
    // Keys / clicks while the test line has the focus.
    SamOrnRequests TestLineKeyDown(const KeyEvent& e);
    SamOrnRequests TestLineKeyUp(const KeyEvent& e);
    SamOrnRequests TestLineClick(int col, const Modifiers& mods);

    // --- commands (buttons and menus) ----------------------------------
    SamOrnRequests Copy();        // Edit > Copy: the selected lines or columns
    SamOrnRequests CopyAll();     // the Copy button / context menu: the whole sample
    SamOrnRequests Paste();       // Edit > Paste (Shift+Insert): at the cursor, by LastClipboard
    SamOrnRequests PasteWhole();  // the Paste button: clear, then paste (sample, ornament or pattern track)
    SamOrnRequests Cut();         // context menu Cut: copy all, clear
    SamOrnRequests Clear();       // the Clear button
    SamOrnRequests SetLength(int length);  // the Length box (1..64)
    SamOrnRequests SetLoop(int loop);      // the Loop box (0..length-1)
    // The Unloop button: repeat the loop `count` times (0: to the end of
    // the sample); calcSlides bakes the accumulations into plain values.
    SamOrnRequests Unloop(int count, bool calcSlides);
    SamOrnRequests SetToneShiftAsNote(bool on);
    SamOrnRequests SetOctave(int octave);
    // A plugin's sample, as one undo step when undoable.
    SamOrnRequests Replace(int index, const vt::Sample& value, bool undoable);
    // C# ChildForm.SwapSamples (the samples grid's menu, "Swap Samples a<>b"):
    // samples a and b (1..31) change places, and so do their numbers in
    // every pattern of the module (all 256 lines; the C# only the lines
    // within each pattern's length). One undo step (C# AddUndo(SwapSamples)).
    // The pattern view must be redrawn too.
    SamOrnRequests Swap(int a, int b);
    // SwapSamples1_Click: the copied sample with the shown one; resets
    // copiedSample.
    SamOrnRequests SwapWithCopied();
    // C# PackSamples1_Click ("Pack Samples"): the samples move down over
    // the empty ones (VTModule::IsSampleEmpty) by swaps, so that the used
    // ones are numbered from 1 without gaps; the patterns follow. One undo
    // step (the C#: one per swap). Resets copiedSample.
    SamOrnRequests Pack();
    // C# Samples.CopiedSample: the sample shown when Copy / Copy all / Cut
    // last took it (or a part), -1 none. The grid's menu item reads "Swap
    // Samples <copied><><shown>" (the grid's sample names) and is enabled
    // while copiedSample >= 0 and != SampleIndex(); otherwise "Swap Samples
    // ...", disabled. (The C# never set it, so the item was always
    // disabled; it also reset it when the samples tab was left.)
    int copiedSample = -1;

    SamOrnRequests Undo();
    SamOrnRequests Redo();
    bool CanUndo() const { return undoPos_ > 0; }
    bool CanRedo() const { return undoPos_ < undo_.size(); }
    void ClearUndo();
    // The preview button: play the test line.
    SamOrnRequests Preview();
    // MIDI keys while the samples tab is shown (SamplesMidiNoteOn/Off).
    SamOrnRequests MidiNoteOn(int note);
    SamOrnRequests MidiNoteOff(int note);

    // The test line's note became `note` (C# Samples.RecalcBaseNote).
    void RecalcBaseNote(int newBaseNote);
    // C# Samples.SetNote: makes `line` sound `note` relative to the test
    // line's note (-2 = sound off).
    void SetNote(int note, int line, int volume, bool calcOctave, bool setTone);

    // --- files ---------------------------------------------------------
    // Loads a .vts ("[Sample]" then one sample line per tick) into the shown
    // sample (index -1, undoable) or into slot `index` (the browser preview
    // uses vt::PreviewSampleIndex). false + error on failure.
    bool LoadFile(const std::string& path, std::string& error, SamOrnRequests* requests = nullptr, int index = -1);
    // Plays a .vts from the browser without touching the shown sample.
    SamOrnRequests PreviewFile(const std::string& path, std::string& error);
    bool SaveFile(const std::string& path, std::string& error) const;
    // The text of a .vts / parsing it (exposed for tests).
    static std::string FormatVts(const vt::Sample* sample);
    static bool ParseVts(const std::string& text, vt::Sample& sample);

private:
    struct Cursor {
        int x = 0, y = 0, shownFrom = 0;
    };
    struct UndoEntry {
        int index = 1;
        vt::Sample before, after;
        Cursor cursorBefore, cursorAfter;
        std::vector<std::pair<int, int>> swaps;  // Swap / Pack: these swaps, in order (undo: reversed)
    };

    vt::Sample& validate();  // C# ValidateSample2(SampleIndex)
    void begin();
    void commit(SamOrnRequests& r);
    void selectionOff(SamOrnRequests& r);
    void resetVolumeBuf();
    SamOrnRequests keyDown(const KeyEvent& e);
    void moveDown(bool clearSelection);
    void moveUp(bool clearSelection);
    void moveLeft();
    void moveRight();

    enum class Toggle {
        MixTone, MixNoise, MaskEnv, SgnTone, SgnNoise, AccTone, AccNoise, AccVol, SgnToneP, SgnToneM, SgnNoiseP,
        SgnNoiseM, AccVolP, AccVolM, AccTone_, AccNoise_, AccVol_, AccToneA, AccNoiseA
    };
    enum class Number { Tone, Noise, NoiseAbs, Vol };
    void doToggle(Toggle t, SamOrnRequests& r);
    void doToggleSpace(SamOrnRequests& r);
    void doToggleAccA(SamOrnRequests& r);
    void doNumber(Number n, SamOrnRequests& r);
    void doDigit(int n, SamOrnRequests& r);
    void increaseCols(const Modifiers& mods, SamOrnRequests& r);
    void decreaseCols(const Modifiers& mods, SamOrnRequests& r);
    void clearCols(SamOrnRequests& r);
    void clearShownSample();
    void copyToBuffer(bool all, SamOrnRequests& r);
    void pasteFromBuffer(bool all, SamOrnRequests& r);
    void pasteOrnament(SamOrnRequests& r);
    void pastePattern(SamOrnRequests& r);
    void ctrlShiftNote(const KeyEvent& e, SamOrnRequests& r);
    bool drawOnSample(int x, int y, int lineNum, bool everywhere);
    void mouseDown(const MouseCell& m, SamOrnRequests& r);
    void mouseMove(const MouseCell& m, SamOrnRequests& r);
    void wheel(const MouseCell& m, SamOrnRequests& r);
    void restore(const vt::Sample& s, const Cursor& c, int index, SamOrnRequests& r);

    void swapSlots(int a, int b);  // the swap itself, patterns included
    void pushSwaps(std::vector<std::pair<int, int>> swaps, SamOrnRequests& r);
    void replaySwaps(const UndoEntry& u, bool undo, SamOrnRequests& r);

    vt::VTM* vtm_ = nullptr;
    int sampleIndex_ = 1;

    // volume shifting of a selection keeps the shape past 0 / 15
    std::array<int, 64> volumeL_{}, volumeR_{};

    // mouse
    bool leftDown_ = false, rightDown_ = false;
    bool leftMouse_ = false, rightMouse_ = false;  // SamplesLeftMouseButton / SamplesRightMouseButton
    int clickStartLine_ = 0;
    float lastMouseY_ = 0;
    int lastCursorX_ = -1, lastCursorY_ = -1;
    bool drawOnlyT_ = false, drawOnlyN_ = false, drawOnlyE_ = false, drawOnlyToneSign_ = false,
         drawOnlyNoiseSign_ = false;
    bool tneValue_ = false, positiveSign_ = false;
    bool dragUndo_ = false;

    int currentMidiNote_ = -1;

    // undo
    std::vector<UndoEntry> undo_;
    size_t undoPos_ = 0;
    std::optional<vt::Sample> snap_;
    Cursor snapCursor_;
    int snapIndex_ = 1;
};

} // namespace editor
