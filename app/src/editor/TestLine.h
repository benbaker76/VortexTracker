// The test line of the sample and ornament editors (port of the C#
// TestLine control, TestLine.cs): one pattern line, channel A only, kept in
// the module's reserved pattern (line 1 for the samples tab, line 0 for the
// ornaments tab). Typing a note in it (or Shift+note in the editor above it)
// plays the line, so the sample/ornament being edited can be heard.
//
//   EEEE|NN|NNN SEOV CDPP
//   0123 56 8    2345 7890   <- cursor columns (12 = sample, 14 = ornament)
#pragma once

#include "editor/Input.h"
#include "editor/SamOrnCommon.h"

#include <functional>
#include <string>

namespace vt {
class VTM;
struct Line;
struct Pattern;
}

namespace editor {

class TestLine {
public:
    explicit TestLine(bool testSample) : testSample(testSample) {}

    // The module whose reserved pattern holds the line.
    vt::VTM* vtm = nullptr;
    // true: the samples tab's line (ReservedPattern line 1); false: the
    // ornaments tab's (line 0).
    bool testSample;
    int cursorX = 8;   // character column, see the picture above
    int testOct = 4;   // the octave notes are typed in (1..8)
    // The next PlayCurrentNote is a file-browser preview: the line is
    // copied to line 3 (sample) / 2 (ornament) with sample/ornament 32
    // (vt::PreviewSampleIndex / PreviewOrnamentIndex) and that is played.
    bool preview = false;

    // Auto envelope (C# ChildForm.AutoEnv, AutoEnv0/AutoEnv1): typing a note
    // with envelope shape 8, 10, 12 or 14 sets the line's envelope period
    // from the note's frequency.
    bool autoEnv = false;
    int autoEnv0 = 1;
    int autoEnv1 = 1;

    // Set by the owning editor.
    std::function<void(int note)> onBaseNoteChanged;  // a new note typed (sample editor: RecalcBaseNote)
    std::function<void(int index)> onSampleNumber;     // a sample number typed/stepped (sample test line)
    std::function<void(int index)> onOrnamentNumber;   // an ornament number typed (ornament test line)

    int LineIndex() const { return testSample ? 1 : 0; }
    vt::Line* Line() const;
    // The text as the control shows it.
    std::string Text() const;
    // The caret's width in characters (3 on the note, else 1).
    int CaretWidth() const { return cursorX == 8 ? 3 : 1; }

    // TestLine_KeyDown / KeyUp. `forwardToEditor` is set when the key belongs
    // to the editor above (Ctrl+NumPlus/NumMinus).
    SamOrnRequests KeyDown(const KeyEvent& e);
    SamOrnRequests KeyUp(const KeyEvent& e);
    // A click on character column `col` (TestLine_MouseDown).
    SamOrnRequests Click(int col, const Modifiers& mods);
    bool forwardToEditor = false;

    // Plays the line as it is (PlayCurrentNote).
    SamOrnRequests PlayCurrentNote();
    // MIDI note on/off while the test line has the focus.
    SamOrnRequests MidiOn(int note);
    SamOrnRequests MidiOff(int note);
    // Focus left the line (TestLine_Leave).
    void Leave() { keyPressed_.clear(); }
    // Called by the editors when a key they forward is a note (Shift+note).
    SamOrnRequests NoteKey(const KeyEvent& e) { return doNoteKey(e); }
    // Remembers a key as the one being held (its KeyUp stops the sound).
    void SetKeyPressed(const KeyEvent& e);
    bool IsKeyPressed(const KeyEvent& e) const;

    // C# ChildForm.DoAutoEnv for a reserved-pattern line.
    void DoAutoEnv(int line);

    // C# OpenSampleOrnament's data side (Ctrl+click in the pattern editor):
    // copies the note, sample, ornament, volume, envelope, command and the
    // line's envelope/noise at (line, channel) of `pattern` into reserved
    // line 0, looking back for whatever is blank. The caller then shows the
    // sample (cursor on a sample column) or ornament (on an ornament column)
    // given back.
    static void FillFromPattern(vt::VTM& vtm, const vt::Pattern& pattern, int line, int channel, int& sample,
                                int& ornament);

    // ChildForm.ColSpace / ColTabs, the pattern line's column layout.
    static bool ColSpace(int x);

private:
    SamOrnRequests doNoteKey(const KeyEvent& e);
    SamOrnRequests doOtherKeys(const KeyEvent& e);
    SamOrnRequests openSample();
    SamOrnRequests openOrnament();
    static std::string keyId(const KeyEvent& e);

    std::string keyPressed_;
    int currentMidiNote_ = -1;
};

} // namespace editor
