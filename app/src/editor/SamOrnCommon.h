// What the sample editor, the ornament editor and their test lines share:
// the clipboards, the requests they hand back to the host, the note keys,
// and a mouse event already turned into a character cell.
//
// Port of the sample/ornament parts of the C# ChildForm/MainForm
// (VortexTracker-CSharp/VortexTracker). No UI here: the editors can be driven
// by tests.
#pragma once

#include "editor/Input.h"

#include <vt/Pattern.h>
#include <vt/Sample.h>

#include <string>

namespace vt {
class VTM;
}

namespace editor {

// MainForm.LastClipboard: what the last Copy took, so Paste in the sample or
// ornament editor knows what to convert (a pattern track, a sample, an
// ornament).
enum class LastClipboard { None, Tracks, Samples, Ornaments };

// MainForm.TracksCopy: a part of one pattern channel copied in the pattern
// editor. The pattern editor fills it when it copies; the sample and
// ornament editors paste it as a sample ("paste pattern to sample": the
// player is run over the lines) or as an ornament (the notes, each held for
// the speed).
struct TracksCopy {
    const vt::VTM* srcVtm = nullptr;  // the module it was copied from (must outlive the paste)
    vt::Pattern pattern;              // the whole pattern (lines fromLine..toLine are the copy)
    int patternIndex = 0;             // PatNum
    int positionIndex = 0;            // the position the source editor was showing (the player is rolled to it)
    int channel = 0;                  // 0..2
    int fromLine = 0;
    int toLine = 0;
    bool ornament = false;            // the ornament column was in the selection
    bool command = false;             // the command columns were in the selection
};

// MainForm.SampleCopy: a block of sample columns (Ctrl+drag / Ctrl+arrows).
// Columns: 1 T, 2 N, 3 E, 4 tone shift (+accumulation), 5 noise/envelope
// shift (+accumulation), 6 volume (+slide).
struct SampleColumnCopy {
    vt::Sample sample;  // the sample at the time of the copy
    int fromColumn = 0, toColumn = 0;
    int fromLine = 0, toLine = 0;
    bool ready = false;
};

// The clipboards are global, as in the C# (MainForm statics): one module's
// sample can be pasted into another's. vt::Main::BuffSample and
// vt::Main::BuffOrnament hold the copied sample/ornament.
struct SamOrnClipboard {
    LastClipboard last = LastClipboard::None;
    TracksCopy tracks;
    SampleColumnCopy sampleColumns;

    static SamOrnClipboard& Get();
};

// What an editor asks of its host after an event. Everything is optional;
// Merge() ors two together.
struct SamOrnRequests {
    bool redraw = false;            // draw the editor (and its test line) again
    bool modified = false;          // the module changed (C# SongChanged / BackupSongChanged)
    bool lengthLoopChanged = false; // refresh the Length / Loop boxes from the shown sample/ornament
    bool indexChanged = false;      // the shown sample/ornament number changed (refresh the number box and the grid)
    bool octaveChanged = false;     // the editor's octave box changed (Alt+1..8)
    bool focusTestLine = false;     // ` (tilde): move the keyboard focus to the test line
    bool focusEditor = false;       // ` on the test line: back to the editor
    // Play line N of vtm.ReservedPattern (the test lines: 0 ornament, 1
    // sample, 2 ornament preview, 3 sample preview). Host: unless the module
    // or a pattern is playing, WaveOutAPI::EnqueuePlayLine(vtm, -1, N).
    int playTestLine = -1;
    // Stop the line preview. Host: if AY::PlayMode == PlayLine and
    // WaveOutAPI::IsPlaying, WaveOutAPI::ResetPlaying().
    bool stopTestLine = false;
    // From a test line (Ctrl+Enter / Ctrl+click): show this sample/ornament
    // in its editor (switch tab, call SetSampleIndex/SetOrnamentIndex, focus
    // that editor's test line). The test lines' contents are already copied.
    int openSample = -1;
    int openOrnament = -1;
    std::string message;            // a C# MessageBox: show it to the user

    void Merge(const SamOrnRequests& o);
};

// MainForm.NoteKeys: the note a key stands for, -3 if none. 'a' is -2
// (R--), 'k' -1 (---), z s x d c v g b h n j m , l . ; / = C-1..E-2 and
// q 2 w 3 e r 5 t 6 y 7 u i 9 o 0 p [ = ] = C-2..G-3, as in the tracker.
// Looks at Key::Character's text (lower case).
int NoteKey(const KeyEvent& e);
// The character of a Key::Character event, lower case, or 0.
char KeyChar(const KeyEvent& e);
// 0..15 for 0-9 / a-f, else -1.
int HexKey(const KeyEvent& e);

// A mouse event in an editor's character grid (the views compute it: see
// SampleView::HitTest / OrnamentView::HitTest).
struct MouseCell {
    MouseEvent::Type type = MouseEvent::Type::Move;
    MouseButton button = MouseButton::None;
    Modifiers mods;
    int col = 0;          // character column from the view's left edge
    int row = 0;          // character row from the view's top (may be <0 or >= rows while dragging)
    float y = 0;          // pixels from the view's top (drags start after 8 px of movement, as in C#)
    float wheelDelta = 0; // MouseEvent::wheelDelta
};

// Equality of the model values (for undo snapshots).
bool SameTick(const vt::SampleTick& a, const vt::SampleTick& b);
bool SameSample(const vt::Sample& a, const vt::Sample& b);

// ChildForm.Ns: a 5-bit signed noise/envelope shift.
int8_t Ns(int n);

} // namespace editor
