// The pattern editor's model: cursor, selection, note and hex entry, line
// insert/delete, transposition, clipboard (Vortex Tracker's own text and the
// OpenMPT / Renoise / FamiTracker formats) and undo/redo, for one song of one
// to three sound chips (TurboSound). No UI here: the host feeds it
// editor::KeyEvent / MouseEvent and acts on the requests it hands back;
// PatternView draws what it holds.
//
// Port of the pattern parts of the C# ChildForm.cs / Tracks.cs / MainForm.cs
// (VortexTracker-CSharp/VortexTracker), with the C# names kept where the
// behaviour is the C#'s: CursorX, CursorY, ShownFrom, CenterLineIndex,
// SelectionX/Y, DoStep, ChangeNote, ChangeTracks, AddUndo, DoUndo...
//
// Columns (C# Tracks.CursorX), counted from the first envelope digit:
//
//     0123 56 8   12 13 14 15  17 18 19 20 | 22 ... 34 | 36 ... 48
//     EEEE NN NNN S  E  O  V   C  D  P  P  |  channel 2 |  channel 3
//
// so the channel at column x is ChanAlloc[(x - 8) / 14] and its fields are at
// 8 + 14c + {0 note, 4 sample, 5 envelope, 6 ornament, 7 volume, 9 command,
// 10 delay, 11/12 parameter}.
//
// Lines (as in C#): the line under the cursor is
// ShownFrom - CenterLineIndex + CursorY. Normally CursorY == CenterLineIndex
// (the cursor line stays in the middle of the view and the pattern scrolls);
// the mouse and Page Up/Down at the pattern's ends move CursorY off it.
// The view says how many lines it shows (SetVisibleLines).
#pragma once

#include "editor/Input.h"

#include <vt/Pattern.h>
#include <vt/VTM.h>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace editor {

// C# TChangeAction, the members the pattern editor and its neighbours use.
enum class ChangeAction {
    ChangeNote,
    ChangeNoteAndParams,
    ChangeEnvelopePeriod,
    ChangeNoise,
    ChangeSample,
    ChangeEnvelopeType,
    ChangeOrnament,
    ChangeVolume,
    ChangeSpecialCommandNumber,
    ChangeSpecialCommandDelay,
    ChangeSpecialCommandParameter,
    LoadPattern,
    InsertPatternFromClipboard,
    PatternInsertLine,
    PatternDeleteLine,
    PatternClearLine,
    PatternClearSelection,
    TransposePattern,
    TracksManagerCopy,
    ExpandCompressPattern,
    ChangePatternContent,       // SavePatternUndo / SavePatternRedo
    InsertPosition,             // SavePositionsUndo / SavePositionsRedo (the position list)
    ChangePositionsAndPatterns, // SaveTrackUndo / SaveTrackRedo (positions + every pattern)
};

// C# ColorThemes.GridColor: the colour numbers MainForm.SetPositionColor
// stores in vt::Position::Colors (0 = no colour). The position list's
// "Set Color" submenu lists them as Light5, Light4, Light3, Light2, Light1,
// Default, Red, Green, Blue, Maroon, Purple, Gray, Teal (Black, 8, has a
// handler, PositionColorBlackClick, but no menu item).
enum class PositionColor : int {
    Default = 0,  // GridColor.White
    Red = 1,
    Green = 2,
    Blue = 3,
    Maroon = 4,
    Purple = 5,
    Gray = 6,
    Teal = 7,
    Black = 8,
    Light1 = 9,
    Light2 = 10,
    Light3 = 11,
    Light4 = 12,
    Light5 = 13,
};

// How positions dragged in the position list are dropped (C#
// PositionsGrid_DragDrop): a plain drag moves them (POS_MOVE), Ctrl copies
// them (POS_COPY), Shift clones them, the copies getting new patterns with
// the same content. (C# Shift+Ctrl: its OperationType said copy but no
// branch ran; the host should pass Copy.)
enum class PositionDrop { Move, Copy, Clone };

// What the host must do after an event. Several may be set at once.
struct EditorRequests {
    bool handled = false;          // the editor used the key / mouse event
    bool redraw = false;           // draw the pattern view again
    bool modified = false;         // the module changed (C# SongChanged): mark the file dirty
    bool lengthChanged = false;    // pattern data that changes the song's length/time changed (C# CalcTotLen):
                                   // speed commands, line insert/delete, pattern length
    bool positionChanged = false;  // the shown position or pattern changed: select it in the position list,
                                   // refresh the pattern number / length boxes
    bool positionsModified = false;// the position list itself changed (undo/redo of a position edit)
    bool chipChanged = false;      // the cursor moved to another chip's tracks (TurboSound)
    bool settingsChanged = false;  // octave, auto step, auto envelope, the toggles: refresh their widgets

    // Note preview (C# RestartPlayingNote / RestartPlayingLine). The host plays
    // line `previewLine` of pattern `previewPattern` of chip `previewChip`'s
    // module as a sustained line (vt::WaveOutAPI::EnqueuePlayLine(vtm, pattern,
    // line); for TurboSound, EnqueuePlayPatternLine with all the chips and
    // VTModule::UnlimitedDelay = true), after stopping whatever plays. The
    // C# first rolled the player from the pattern's start to the line so the
    // sample/ornament/volume in force are heard: EnqueuePlayLine is that.
    bool previewLine = false;
    int previewChip = 0;
    int previewPosition = 0;
    int previewPattern = 0;
    int previewLineIndex = 0;

    // Enter: play the pattern from the cursor line while the key is held
    // (C# RestartPlaying(true, true)); with Shift the line loops
    // (UnlimitedDelay). The host plays pattern `previewPattern` from
    // `previewLineIndex` (all chips for TurboSound) and stops at stopPreview.
    bool playPatternFromLine = false;
    bool loopLine = false;

    // The key that started a preview was released (C# Tracks_KeyUp /
    // TracksMidiNoteOff): stop the line/pattern preview (ResetPlaying for
    // PlayLine, StopPlaying otherwise).
    bool stopPreview = false;

    // Space (the C# PlayStop hotkey): the host's Play/Stop.
    bool playStop = false;

    // Ctrl+Enter / Ctrl+click on a sample or ornament column: open that
    // sample (openSample > 0) or ornament (openOrnament >= 0) in its editor.
    // The numbers are the line's, or the last one above it in the channel.
    int openSample = -1;
    int openOrnament = -1;
    int openNote = -1;             // the note in force there (for the test line), -1 none

    // Keys the C# pattern editor handed to the window around it.
    bool focusPositions = false;   // ` (tilde): focus the position list
    bool toggleSoloChannel = false;// Caps Lock / Numpad *: solo/unsolo the channel under the cursor
    int soloChannel = -1;          //   (module channel 0..2)

    std::string message;           // a C# MessageBox: show it to the user

    void Merge(const EditorRequests& o);
};

// C# Tracks.LastNoteParams: the last sample/envelope/ornament/volume typed
// in each channel, copied onto new notes when "use last note params" is on.
struct LastNoteParams {
    int line = 0;
    uint8_t sample = 0;
    uint8_t ornament = 0;
    int8_t volume = 0;
    uint8_t envelope = 0;
};

class PatternEditor {
public:
    // C# ChildForm.NotePoses etc.
    static constexpr int NotePoses[3] = {8, 22, 36};
    static constexpr int SamPoses[3] = {12, 26, 40};
    static constexpr int OrnPoses[3] = {14, 28, 42};
    static constexpr int MaxCursorX = 48;
    static bool ColSpace(int x);   // a column between fields (the cursor skips it)
    static bool IsNotePos(int x);
    static bool IsEnvelopePos(int x) { return x >= 0 && x <= 3; }
    static bool IsChannelPos(int x);  // C# ChanPoses
    // The ClipHdrPat line of VT's own pattern clipboard text.
    static constexpr const char* ClipHeader = "Vortex Tracker II v2.0 Pattern";

    // An undo record (C# ChangeListItem).
    struct UndoParams {  // C# ChangeParams: where the editor was
        int pattern = 0;
        int position = -1;  // -1: the pattern was not shown through the position list
        int cursorX = 0;
        int cursorY = 0;
        int shownFrom = 0;
    };
    struct UndoRecord {
        ChangeAction action = ChangeAction::ChangeNote;
        int line = 0;
        int channel = 0;
        UndoParams oldParams, newParams;
        int oldValue = 0, newValue = 0;           // single values (note, envelope period, digit fields)
        vt::ChannelLine oldChannel, newChannel;   // ChangeNoteAndParams
        std::unique_ptr<vt::Pattern> pattern;     // swapped with the module's on undo/redo (pattern ops)
        std::unique_ptr<vt::Pattern> oldPattern, newPattern;  // ChangePatternContent
        std::unique_ptr<vt::Position> positions;  // swapped with the module's (InsertPosition, ChangePositionsAndPatterns)
        std::vector<std::pair<int, vt::Pattern>> oldPatterns, newPatterns;  // ChangePositionsAndPatterns
        std::vector<int> nilPatterns;             // patterns that did not exist before it
        std::vector<int> newNilPatterns;          // patterns that did not exist after it (redo removes them)
        // SwapChannels across chips: the other chip whose top record is this
        // one's pair; undo/redo of one does the other too (C# OtherMDI,
        // which the C# set but never read).
        int pairedChip = -1;
    };

    PatternEditor();

    // ---- The song --------------------------------------------------------
    // One module per chip (1-3); null entries end the list. Resets the
    // cursors, selections and undo lists. The modules must outlive the editor
    // (or the next SetModules call).
    void SetModules(vt::VTM* chip0, vt::VTM* chip1 = nullptr, vt::VTM* chip2 = nullptr);
    int ChipCount() const { return chipCount_; }
    int Chip() const { return chip_; }
    // Switches the edited chip (the C# window). The new chip's tracks keep
    // their own cursor; the line is synchronised by time as C# did.
    EditorRequests SetChip(int chip);
    vt::VTM* Module(int chip) const;
    vt::VTM* Module() const { return Module(chip_); }

    // ---- What is shown ---------------------------------------------------
    int PositionIndex(int chip) const { return st(chip).positionIndex; }
    int PositionIndex() const { return st().positionIndex; }
    int PatternIndex(int chip) const { return st(chip).patternIndex; }
    int PatternIndex() const { return st().patternIndex; }
    // The pattern shown (null when the module has none at that number yet:
    // it is created on the first edit, as C# ValidatePattern2 did).
    const vt::Pattern* ShownPattern(int chip) const;
    const vt::Pattern* ShownPattern() const { return ShownPattern(chip_); }
    int ShownPatternLength(int chip) const;
    int ShownPatternLength() const { return ShownPatternLength(chip_); }
    // C# SelectPosition2: show position `position` (and its pattern) at line 0.
    EditorRequests SelectPosition(int position, int chip = -1);
    // C# ChangePattern: show pattern `pattern` (it need not be in the list).
    EditorRequests SelectPattern(int pattern, int chip = -1);
    // C# MainForm.RedrawPlWindow: the player is at (position, pattern, line)
    // on `chip`: show it with the line in the cursor row.
    EditorRequests FollowPlay(int chip, int position, int pattern, int line);

    // ---- The view's geometry ----------------------------------------------
    // How many lines the view shows (C# VisibleLineCount = height / line
    // height + 1, see PatternView::VisibleLines); CenterLineIndex is half of
    // it. Keeps the cursor on the same pattern line.
    void SetVisibleLines(int visibleLineCount);
    int VisibleLineCount() const { return visibleLineCount_; }
    int CenterLineIndex() const { return centerLineIndex_; }

    // ---- Cursor and selection (the current chip unless given) ---------------
    int CursorX(int chip) const { return st(chip).cursorX; }
    int CursorX() const { return st().cursorX; }
    int CursorY(int chip) const { return st(chip).cursorY; }
    int CursorY() const { return st().cursorY; }
    int ShownFrom(int chip) const { return st(chip).shownFrom; }
    int ShownFrom() const { return st().shownFrom; }
    int CurrentPatternLine(int chip) const;
    int CurrentPatternLine() const { return CurrentPatternLine(chip_); }
    int CurrentChannel() const;  // module channel under the cursor (C# CurrentChannel)
    int SelectionX(int chip) const { return st(chip).selectionX; }
    int SelectionY(int chip) const { return st(chip).selectionY; }
    bool SelectionVisible(int chip) const { return st(chip).selectionVisible; }
    bool IsSelected(int chip) const;  // C# Tracks.IsSelected: the anchor is not the cursor
    bool IsSelected() const { return IsSelected(chip_); }
    // Puts the cursor at (line, column); keeps it in the middle row.
    void SetCursor(int line, int cursorX);
    void SelectAll();         // C# Tracks.SelectAll (Ctrl+A)
    // C# Tracks.DoHint: what the field under the cursor holds and its keys
    // (the status bar / tooltip text; lines separated by '\n'). Empty while
    // something is selected.
    std::string Hint() const;
    void RemoveSelection();   // C# Tracks.RemoveSelection

    // ---- Input -----------------------------------------------------------
    // Keys with the C# default bindings (see the .cpp header for the table).
    // The host handles its own global shortcuts (open/save, F5-F8, Esc...)
    // first and passes the rest here; Ctrl/Alt chords the editor does not
    // know come back unhandled.
    EditorRequests OnKeyDown(const KeyEvent& e);
    EditorRequests OnKeyUp(const KeyEvent& e);
    // Mouse in the view; (col, row) is the character cell under the pointer
    // from PatternView::HitTest: col counted from the first envelope digit
    // (C# x / CharWidth - TracksCursorXLeft, may be negative), row from the
    // view's top line (may be outside 0..VisibleLineCount-1 while dragging).
    EditorRequests OnMouse(const MouseEvent& e, int col, int row);
    // A MIDI keyboard (C# TracksMidiNoteOn/Off): note 0..95 (C-1 = 0).
    EditorRequests MidiNoteOn(int note);
    EditorRequests MidiNoteOff(int note);

    // ---- Commands (menu items; the keys call these too) --------------------
    EditorRequests Undo();
    EditorRequests Redo();
    bool CanUndo() const { return st().changeCount > 0; }
    bool CanRedo() const { return st().changeCount < st().changeTop; }
    // VT's own clipboard text (C# Tracks.CopyToClipboard): the header line and
    // one line per pattern line, the fields outside the selection blanked.
    // Also fills SamOrnClipboard (MainForm.TracksCopy) for the sample and
    // ornament editors' "paste pattern".
    std::string CopyText();
    EditorRequests Copy();     // CopyText() to the clipboard
    EditorRequests Cut();      // Copy + ClearSelection
    // C# PasteFromClipboard: VT's text, or OpenMPT ("ModPlug Tracker ...") or
    // Renoise XML text, at the cursor / into the selection. merge: empty
    // fields of the clipboard keep what is there.
    EditorRequests PasteText(const std::string& text, bool merge = false);
    EditorRequests Paste(bool merge = false);  // the clipboard's text
    EditorRequests ClearSelection();           // C# Tracks.ClearSelection (Delete)
    // "Copy to OpenMPT / Renoise / FamiTracker" (C# CopyToModplug etc.): the
    // selected channels as those trackers' clipboard text. Empty if nothing is
    // selected. FamiTracker's clipboard is binary, in the clipboard format
    // named vt::VTModule::FamiClipboardFormatName ("FamiTracker Pattern").
    std::string CopyToModPlugText();
    std::string CopyToRenoiseText();
    std::vector<uint8_t> CopyToFamiTrackerData();
    EditorRequests CopyToModPlug();   // to the text clipboard
    EditorRequests CopyToRenoise();   // to the text clipboard
    EditorRequests CopyToFamiTracker();// to clipboardSetBinary
    EditorRequests PasteFamiTrackerData(const std::vector<uint8_t>& data);
    // C# MainForm.TransposeSelection: notes (or the envelope column, the
    // volume column, the noise column) of the selection / cursor field.
    EditorRequests TransposeSelection(int semitones);
    EditorRequests ExpandPattern();   // C# ExpandPattern (Ctrl+Shift+Num /)
    EditorRequests CompressPattern(); // C# CompressPattern (Ctrl+Shift+Num *)
    EditorRequests InsertLine(bool allColumns);  // Insert / Ctrl+I
    EditorRequests RemoveLine(bool allColumns);  // Backspace / Ctrl+Backspace, Ctrl+Y
    EditorRequests ClearLine(bool allColumns);   // Ctrl+Delete
    // C# ChildForm.SplitPattern (Edit > Split Pattern): the lines from the
    // selection's anchor line (C# Tracks.SelectionY; the cursor line when
    // nothing is selected) to the end move to a new pattern (the next unused
    // number) in a new position after the shown one, which is then shown.
    // Nothing at line 0, past the pattern's end, with a full position list or
    // no free pattern number. Undoable (SaveTrackUndo/Redo).
    EditorRequests SplitPattern();
    // C# ChildForm.PackPattern (Edit > Pattern Packer): the selection's lines
    // (all the pattern when nothing is selected) lose their empty lines, the
    // speed (Bxx) commands keeping the timing: a port of the original's
    // TPatternsPacker (PatternPacker.pas). Message "Pattern Block Too Small to
    // Pack." under 3 lines; nothing when there is no empty line to remove.
    // Undoable (SavePatternUndo/Redo).
    EditorRequests PackPattern();
    // C# ChildForm.DoSwapChannels (Edit > Swap Channels Left / Right; the C#
    // actions' shortcuts were Ctrl+Left / Ctrl+Right, which this editor's
    // keys use to move by field). The selected lines (the cursor line when
    // nothing is selected) of the selected channels: three rotate, two swap,
    // one swaps with its neighbour - past the first / last channel, with the
    // previous / next chip's last / first channel (TurboSound; the cursor
    // goes there: chipChanged), or with the other end on one chip.
    // Undoable (SavePatternUndo/Redo; across chips, one undo step on both).
    EditorRequests SwapChannels(bool right);

    // ---- Position list commands (the C# MainForm PopupMenu1 items) ----------
    // The host's position list passes its selection (fromPosition..toPosition,
    // one position: from == to). The MainForm guarded Renumber and Clean with
    // "not while the module plays" (WaveOutAPI::IsPlaying && AY::PlayMode ==
    // PlayModule): the host does that.
    //
    // C# ChildForm.RenumberPatterns ("Renumber Patterns"): the patterns are
    // numbered 0, 1, 2... in the order of their first position; patterns no
    // position uses are dropped (as the original). Undoable: the C# saved only
    // the position list (SavePositionsUndo), so undo lost the patterns; this
    // saves the patterns too (SaveTrackUndo/Redo).
    EditorRequests RenumberPatterns();
    // C# ChildForm.CleanPatterns ("Clean Selected Pattern(s)"): every pattern
    // of positions fromPosition..toPosition is emptied and gets the default
    // length (VTModule.CleanPattern). Undoable (SaveTrackUndo/Redo).
    EditorRequests CleanPatterns(int fromPosition, int toPosition);
    // C# ChildForm.AutoNumeratePatterns ("Fill Empty Positions"): `position`
    // is the position list's selection's left cell (C# Selection.Left), past
    // the list's end; the positions from the end to it get new patterns
    // numbered on from the highest used one, as long as the last position's
    // pattern. Nothing if `position` is in the list. Undoable (C#:
    // SavePositionsUndo only, leaving the new patterns' lengths; here
    // SaveTrackUndo/Redo). C#'s counter started at Int32.MaxValue and
    // overflowed; the original started at the highest pattern number used.
    // Stops at the last pattern number (C# left the rest of the new positions
    // at pattern 0; here the list ends there).
    EditorRequests AutoNumeratePatterns(int position);
    // C# ChildForm.ChangePatternsLength ("Change Patterns Length..."): the
    // patterns of positions fromPosition..toPosition (-1: the shown position)
    // get `length` lines. The MainForm asked first, again until the answer is
    // a number in range: InputQuery(product name, "Enter New Length For
    // Selected Patterns From 1 to 256", initially empty).
    // Undoable (SaveTrackUndo/Redo).
    EditorRequests ChangePatternsLength(int length, int fromPosition = -1, int toPosition = -1);
    // C# MainForm.SetPositionColor ("Set Color" submenu): the colour of
    // positions from..to (vt::Position::Colors; see PositionColor). The C#
    // then unselected the positions (UnselectPositions). Undoable here
    // (SavePositionsUndo/Redo; the C# was not).
    EditorRequests SetPositionColor(int fromPosition, int toPosition, int color);
    EditorRequests SetPositionColor(int fromPosition, int toPosition, PositionColor color)
    {
        return SetPositionColor(fromPosition, toPosition, static_cast<int>(color));
    }
    // C# MainForm.ResetColors_Click ("Reset Color"): every position's colour
    // back to 0, whatever is selected. The C# asked first: MessageBox "Delete
    // All Colors?" (Yes / No; No does nothing). Undoable here.
    EditorRequests ResetPositionColors();
    // C# PositionsGrid_DragDrop: positions from..to (inclusive) dropped on
    // `dest` (dest may be Positions.Length, the empty cell after the list).
    // Dropped right of the block (dest > to), the block goes after cell dest
    // (moved: it ends at dest; copied: it starts at dest + 1); dropped left
    // (dest < from), it starts at dest; on the empty cell, at the list's end.
    // The loop position follows the position it marked. The first dropped
    // position is then shown (C# PositionMakeSelection; for Copy / Clone at
    // line 0, the cursor on channel A's note). Nothing when dest is inside
    // from..to; a message when a copy would pass 256 positions or a clone
    // finds too few free pattern numbers. One undo step (the positions, or
    // the whole song for Clone).
    EditorRequests DropPositions(int from, int to, int dest, PositionDrop op);

    // Undo records for edits made outside this editor (the position list,
    // the tracks manager, pattern length...), as C# did it: call ...Undo()
    // before the change and ...Redo() after.
    void SavePatternUndo();    // the shown pattern's content and length
    void SavePatternRedo();
    void SavePositionsUndo();  // the position list
    void SavePositionsRedo();
    void SaveTrackUndo();      // the position list and every pattern
    void SaveTrackRedo();
    // C# AddUndo for a pattern op: the pattern before the change is kept.
    void AddPatternUndo(ChangeAction action, int pattern);
    // Forgets the undo list of a chip (-1: all chips), e.g. after loading.
    void DisposeUndo(int chip = -1);
    const std::vector<std::unique_ptr<UndoRecord>>& UndoList(int chip) const { return st(chip).changeList; }
    int UndoCount(int chip) const { return st(chip).changeCount; }
    // The most records kept per chip (0 = no limit, as the C#).
    int undoLimit = 0;

    // ---- Clipboard hooks (the host connects SDL's clipboard) ---------------
    std::function<void(const std::string&)> clipboardSetText;
    std::function<std::string()> clipboardGetText;
    std::function<void(const char* format, const std::vector<uint8_t>&)> clipboardSetBinary;

    // ---- Settings (the C# window's boxes and MainForm options) -------------
    int Octave() const { return octave_; }        // 1..8
    void SetOctave(int octave);
    bool autoStep = false;      // Ctrl+R / Ctrl+Space
    int autoStepValue = 0;      // -256..256 (C# AutoStepUpDown; Ctrl+0..9)
    bool autoEnv = false;       // Ctrl+E / Ctrl+Numpad 0 / Numpad 0
    int autoEnv0 = 1, autoEnv1 = 1;  // the auto envelope ratio
    int stdAutoEnvIndex = 0;
    void ToggleStdAutoEnv();    // Alt+E: the next standard ratio
    bool useLastNoteParams = false;  // C# DupNoteParams (Shift+Esc)
    bool ctrlClickOpens = true;      // Ctrl+click opens the sample/ornament (C# !MainForm.DisableCtrlClick)
    // MoveBetweenPatterns is vt::Main::MoveBetweenPatterns (Shift+`);
    // EnvelopeAsNote, DecBaseLinesOn, DecBaseNoiseOn are vt::Main's too.
    int hlStep = 4;             // highlight every hlStep lines (256: none); C# Tracks.HLStep
    bool autoHL = false;        // C# AutoHL: hlStep from the pattern length (5, 3 or 4)
    void CalcHLStep();
    std::array<int, 3> chanAlloc{0, 1, 2};  // C# MainForm.ChanAlloc: module channel of each shown column
    std::array<int, 3> llTemplate{};  // C# LLTemplate, a chip's (0 none, 1..9)
    std::array<std::array<bool, 3>, 3> muted{};  // C# ChannelState[].Muted, a chip's channels (drawn by the view)
    // True while the module or a pattern plays (C# IsTrackPlaying): the caret
    // and the selection are hidden and the mouse does not move the cursor.
    bool trackPlaying = false;
    // Key repeat for note keys: C# ignored auto-repeat of the key being held
    // (Tracks.KeyPressed). Hex digits repeat.
    const LastNoteParams& LastParams(int channel) const { return st().lastNoteParams[static_cast<size_t>(channel)]; }

    // The column of the cursor in a line string of the view (C#
    // TracksCursorXLeft: 3, or 4 with decimal line numbers).
    static int TracksCursorXLeft();

private:
    struct ChipState {
        vt::VTM* vtm = nullptr;
        int positionIndex = 0;
        int patternIndex = 0;
        int cursorX = 0;
        int cursorY = 0;
        int shownFrom = 0;
        int selectionX = 0;
        int selectionY = 0;
        bool selectionVisible = false;
        bool clicked = false;
        int keyPressed = 0;        // C# Tracks.KeyPressed (normalised key code), 0 none
        int currentMidiNote = -1;
        bool returnAfterPlay = false;
        int returnCursorY = 0, returnShownFrom = 0, returnPosition = 0;
        std::array<LastNoteParams, 3> lastNoteParams{};
        std::vector<std::unique_ptr<UndoRecord>> changeList;
        int changeCount = 0;
        int changeTop = 0;
    };

    ChipState& st(int chip = -1) { return chips_[static_cast<size_t>(chip < 0 ? chip_ : chip)]; }
    const ChipState& st(int chip = -1) const { return chips_[static_cast<size_t>(chip < 0 ? chip_ : chip)]; }
    vt::Pattern* pattern(int index);
    vt::Pattern& validatePattern(int index);  // C# ValidatePattern2
    int patternLength() const { return ShownPatternLength(chip_); }
    int channelAt(int x) const;               // C# MainForm.ChanAlloc[(x - 8) / 14] (C# truncation)

    // C# ChildForm helpers
    void changeNote(int pattern, int line, int channel, int note, EditorRequests& r);
    void changeTracks(int pattern, int line, int channel, int cursorX, int n, bool keyboard, EditorRequests& r);
    void resetLastNoteParams(int pattern, int line, int channel);
    void duplicateNoteParams(int pattern, int line, int channel);
    void doAutoEnv(int pattern, int line, int channel, EditorRequests& r);
    bool doStep(int line, bool forward, bool force);
    UndoRecord& addUndo(ChangeAction action, int par1, int par2);
    void applyUndoParams(const UndoParams& p, EditorRequests& r);
    void showSelection();
    void restartPlayingNote(int line, EditorRequests& r);
    void betweenPatternsUp(EditorRequests& r);
    void betweenPatternsDown(EditorRequests& r);
    void selectPosition2(int position, EditorRequests& r);
    void changePattern(int pattern, EditorRequests& r);
    void synchronizeModules();
    void goToTime(int chip, int time);
    void switchToNextWindow(bool right, bool tab, EditorRequests& r);
    void checkTracksAfterSizeChanged(int newLength);
    void getColsToEdit(bool& envelope, bool& noise, std::array<bool, 3>& tone, bool allPat) const;
    void undoPair(const UndoRecord& u, bool redo, EditorRequests& r);
    int speedAfterLine(int line) const;  // C# RerollToLineNum + PlayArgs.Delay: the speed in force after `line`

    void keyDoCursorDown(const Modifiers& m, EditorRequests& r);
    void keyDoCursorUp(const Modifiers& m, EditorRequests& r);
    void keyDoCursorLeft(const Modifiers& m, EditorRequests& r);
    void keyDoCursorRight(const Modifiers& m, EditorRequests& r);
    void keyDoNextColumn(const Modifiers& m, EditorRequests& r);
    void keyDoNoteKey(int code, const Modifiers& m, EditorRequests& r);
    void keyDoNoteInEnvelope(int code, const Modifiers& m, EditorRequests& r);
    void keyDoOtherKeys(int code, EditorRequests& r);
    void keyPageUp(const Modifiers& m, EditorRequests& r);
    void keyPageDown(const Modifiers& m, EditorRequests& r);
    void jumpToPatStart(bool shift);
    void jumpToPatEnd(bool shift);
    void jumpToLineStart(bool shift);
    void jumpToLineEnd(bool shift);
    void doDiffSlide(EditorRequests& r);
    void openSampleOrnament(EditorRequests& r);
    void moveCursorMouse(int col, int row, bool sel, bool mv, bool butRight, EditorRequests& r);
    void wheel(bool up, bool shift, EditorRequests& r);
    void transposeColumns(int patternIndex, bool isEnvelope, const std::array<bool, 3>& channelTrans, int fromLine,
                          int toLine, int semitones, bool makeUndo, EditorRequests& r);
    bool pasteVT(const std::string& text, bool merge, EditorRequests& r);
    void pasteModPlug(const std::string& text, EditorRequests& r);
    void pasteRenoise(const std::string& text, EditorRequests& r);
    void selectionRect(int& x1, int& x2, int& y1, int& y2) const;
    void channelRange(int x1, int x2, int& fromChan, int& toChan) const;

    std::array<ChipState, 3> chips_{};
    int chipCount_ = 0;
    int chip_ = 0;
    int visibleLineCount_ = 33;
    int centerLineIndex_ = 16;
    int octave_ = 1;
    bool undoWorking_ = false;
    bool pairing_ = false;  // undoing / redoing a record's pair (UndoRecord::pairedChip)
    bool synchronizing_ = false;
    bool mouseLeft_ = false, mouseRight_ = false;
    bool mouseDown_ = false;  // C# Control.MouseButtons (Left or Right) while a key is handled
};

} // namespace editor
