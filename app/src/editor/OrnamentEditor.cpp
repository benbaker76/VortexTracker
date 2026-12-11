#include "editor/OrnamentEditor.h"

#include <vt/Helpers.h>
#include <vt/Main.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace editor {

namespace {

constexpr int MaxLen = vt::MaxOrnamentLength;  // 255

vt::Ornament EmptyOrnament()
{
    vt::Ornament o;
    o.Length = 1;
    o.Loop = 0;
    return o;
}

std::string Lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return s;
}

} // namespace

bool SameOrnament(const vt::Ornament& a, const vt::Ornament& b)
{
    return a.Length == b.Length && a.Loop == b.Loop && a.Offsets == b.Offsets;
}

OrnamentEditor::OrnamentEditor()
{
    testLine.onOrnamentNumber = [this](int index) { SetOrnamentIndex(index); };
}

void OrnamentEditor::SetModule(vt::VTM* vtm)
{
    vtm_ = vtm;
    testLine.vtm = vtm;
    cursorX = cursorY = shownFrom = 0;
    isSelecting = false;
    ClearUndo();
    if (vtm_)
        ornamentIndex_ = std::clamp<int>(vtm_->ReservedPattern.Lines[0].Channel[0].Ornament, 1, 31);
}

SamOrnRequests OrnamentEditor::SetOrnamentIndex(int index)
{
    SamOrnRequests r;
    if (index == 0)
        return r;
    index = std::clamp(index, 1, 31);
    if (index == ornamentIndex_)
        return r;
    isSelecting = false;
    ornamentIndex_ = index;
    if (vtm_)
        vtm_->ReservedPattern.Lines[0].Channel[0].Ornament = static_cast<uint8_t>(index);
    cursorX = cursorY = shownFrom = 0;
    r.indexChanged = r.lengthLoopChanged = r.redraw = true;
    return r;
}

vt::Ornament* OrnamentEditor::ShownOrnament() const
{
    return vtm_ ? vtm_->Ornaments[static_cast<size_t>(ornamentIndex_)].get() : nullptr;
}

vt::Ornament& OrnamentEditor::validate()
{
    auto& slot = vtm_->Ornaments[static_cast<size_t>(ornamentIndex_)];
    if (!slot)
        slot = std::make_unique<vt::Ornament>(EmptyOrnament());
    return *slot;
}

int OrnamentEditor::CharCount() const { return vt::Main::DecBaseLinesOn ? 10 : 9; }
int OrnamentEditor::XShift() const { return vt::Main::DecBaseLinesOn ? 1 : 0; }
int OrnamentEditor::Rows() const { return std::clamp(rows, 1, MaxLen); }

// --- undo ----------------------------------------------------------------

void OrnamentEditor::begin()
{
    snapIndex_ = ornamentIndex_;
    snapCursor_ = {cursorX, cursorY, shownFrom};
    const vt::Ornament* o = ShownOrnament();
    snap_ = o ? *o : EmptyOrnament();
}

void OrnamentEditor::commit(SamOrnRequests& r)
{
    if (!snap_)
        return;
    const vt::Ornament before = *snap_;
    snap_.reset();
    if (!vtm_ || snapIndex_ != ornamentIndex_)
        return;
    const vt::Ornament* o = ShownOrnament();
    const vt::Ornament after = o ? *o : EmptyOrnament();
    if (SameOrnament(before, after))
        return;
    undo_.resize(undoPos_);
    undo_.push_back({ornamentIndex_, before, after, snapCursor_, {cursorX, cursorY, shownFrom}, {}});
    if (undo_.size() > 500)
        undo_.erase(undo_.begin());
    undoPos_ = undo_.size();
    r.modified = r.redraw = true;
    if (before.Length != after.Length || before.Loop != after.Loop)
        r.lengthLoopChanged = true;
}

void OrnamentEditor::ClearUndo()
{
    undo_.clear();
    undoPos_ = 0;
}

void OrnamentEditor::restore(const vt::Ornament& o, const Cursor& c, int index, SamOrnRequests& r)
{
    if (!vtm_)
        return;
    if (index != ornamentIndex_)
        r.Merge(SetOrnamentIndex(index));
    validate() = o;
    cursorX = c.x;
    cursorY = c.y;
    shownFrom = c.shownFrom;
    isSelecting = false;
    r.redraw = r.modified = r.lengthLoopChanged = true;
}

SamOrnRequests OrnamentEditor::Undo()
{
    SamOrnRequests r;
    if (!CanUndo())
        return r;
    const UndoEntry& u = undo_[--undoPos_];
    if (!u.swaps.empty()) {
        replaySwaps(u, true, r);
        return r;
    }
    restore(u.before, u.cursorBefore, u.index, r);
    return r;
}

SamOrnRequests OrnamentEditor::Redo()
{
    SamOrnRequests r;
    if (!CanRedo())
        return r;
    const UndoEntry& u = undo_[undoPos_++];
    if (!u.swaps.empty()) {
        replaySwaps(u, false, r);
        return r;
    }
    restore(u.after, u.cursorAfter, u.index, r);
    return r;
}

// --- helpers -------------------------------------------------------------

void OrnamentEditor::selectionOff(SamOrnRequests& r)
{
    if (isSelecting)
        r.redraw = true;
    isSelecting = false;
}

void OrnamentEditor::clearSelection(SamOrnRequests& r)
{
    if (!isSelecting)
        return;
    vt::Ornament& o = validate();
    for (int i = std::max(0, selectionStart); i <= std::min(selectionEnd, MaxLen - 1); i++)
        o.Offsets[static_cast<size_t>(i)] = 0;
    isSelecting = false;
    r.redraw = true;
}

void OrnamentEditor::clearShown()
{
    vt::Ornament* o = ShownOrnament();
    if (!o)
        return;
    o->Offsets.fill(0);
    cursorX = cursorY = shownFrom = 0;
    o->Length = 1;
    o->Loop = 0;
}

void OrnamentEditor::SetNote(int note, int line, bool calcOctave)
{
    if (!vtm_ || line < 0 || line >= MaxLen)
        return;
    vt::Ornament& o = validate();
    const int baseNote = vtm_->ReservedPattern.Lines[0].Channel[0].Note;
    if (calcOctave)
        note += (octave - 1) * 12;
    if (static_cast<unsigned>(note) >= 96)
        return;
    o.Offsets[static_cast<size_t>(line)] = static_cast<int8_t>(note - baseNote);
}

// C# IncreaseOrnamentValue / DecreaseOrnamentValue: 1, Shift 3, Ctrl 12,
// Ctrl+Shift 5 (the C# added all three for Ctrl+Shift), kept in -96..96.
void OrnamentEditor::stepValue(int line, int delta)
{
    vt::Ornament* o = ShownOrnament();
    if (!o || line < 0 || line >= MaxLen)
        return;
    const int v = std::clamp(o->Offsets[static_cast<size_t>(line)] + delta, -96, 96);
    o->Offsets[static_cast<size_t>(line)] = static_cast<int8_t>(v);
}

void OrnamentEditor::moveDown()
{
    const int cc = CharCount();
    if (cursorY < Rows() - 1)
        cursorY++;
    else if (cursorX < (columnCount - 1) * cc) {
        cursorY = 0;
        cursorX += cc;
    } else if (shownFrom < MaxLen - LineCount())
        shownFrom++;
}

void OrnamentEditor::moveUp()
{
    const int cc = CharCount();
    if (cursorY > 0)
        cursorY--;
    else if (cursorX > 0) {
        cursorY = Rows() - 1;
        cursorX -= cc;
    } else if (shownFrom > 0)
        shownFrom--;
}

// mode 0 Sgn, 1 SgnP, 2 SgnM
void OrnamentEditor::toggleSign(int mode, SamOrnRequests& r)
{
    const vt::Ornament* shown = ShownOrnament();
    const int l = shown ? shown->Length : 1;
    const int i = CurrentLine();
    if (i >= l)
        return;
    int8_t& v = validate().Offsets[static_cast<size_t>(i)];
    if (mode == 0)
        v = static_cast<int8_t>(-v);
    else if (mode == 1)
        v = static_cast<int8_t>(std::abs(v));
    else
        v = static_cast<int8_t>(-std::abs(v));
    r.redraw = true;
}

// --- clipboard -----------------------------------------------------------

void OrnamentEditor::copyToBuffer(bool all, SamOrnRequests& r)
{
    if (!vtm_)
        return;
    if (!isSelecting) {
        selectionStart = selectionEnd = CurrentLine();
        isSelecting = true;
    }
    if (selectionStart == 0 && selectionEnd >= MaxLen - 1)
        all = true;
    copiedOrnament = ornamentIndex_;  // C# Ornaments.CopiedOrnament (never set there)
    SamOrnClipboard::Get().last = LastClipboard::Ornaments;
    vt::Ornament& o = validate();
    if (!vt::Main::BuffOrnament)
        vt::Main::InitBuffOrnament();
    vt::Ornament& b = *vt::Main::BuffOrnament;
    if (all) {
        b.Offsets = o.Offsets;
        b.Loop = o.Loop;
        b.Length = o.Length;
    } else {
        const int len = selectionEnd - selectionStart;
        for (int ff = 0; ff <= len && ff + selectionStart < MaxLen; ff++)
            b.Offsets[static_cast<size_t>(ff)] = o.Offsets[static_cast<size_t>(ff + selectionStart)];
        b.Loop = 0;
        b.Length = len + 1;
    }
    b.CopyAll = all;
    selectionOff(r);
    r.redraw = true;
}

void OrnamentEditor::pasteFromBuffer(SamOrnRequests& r)
{
    if (!vtm_)
        return;
    if (SamOrnClipboard::Get().last == LastClipboard::Tracks) {
        pastePattern(r);
        return;
    }
    if (!vt::Main::BuffOrnament)
        return;
    vt::Ornament& o = validate();
    const vt::Ornament& b = *vt::Main::BuffOrnament;
    const int cur = CurrentLine();
    for (int i = 0; i < b.Length; i++) {
        const int line = cur + i;
        if (line > MaxLen - 1)
            break;
        o.Offsets[static_cast<size_t>(line)] = b.Offsets[static_cast<size_t>(i)];
        if (line >= o.Length)
            o.Length = line + 1;
    }
    if (b.CopyAll && b.Loop + cur < o.Length)
        o.Loop = b.Loop + cur;
    selectionOff(r);
    r.redraw = true;
}

// C# PastePatternToOrnament: the track's notes, each held for the speed
// (the last Bxx, or the source module's), with the track's ornament applied
// when the ornament column was copied, become offsets from the test line's
// note.
void OrnamentEditor::pastePattern(SamOrnRequests& r)
{
    const TracksCopy& tc = SamOrnClipboard::Get().tracks;
    if (!vtm_ || !tc.srcVtm || SamOrnClipboard::Get().last != LastClipboard::Tracks)
        return;
    validate();
    const int chan = std::clamp(tc.channel, 0, 2);
    int lastNote = -3;
    const int baseNote = vtm_->ReservedPattern.Lines[0].Channel[0].Note;
    int ornamentLine = CurrentLine();
    int srcOrnamentNum = 0, srcOrnamentLine = 0, trackSpeed = 0;
    const vt::Ornament* srcOrnament = nullptr;
    const vt::Pattern& pattern = tc.pattern;
    const auto chanLine = [&](int line) -> const vt::ChannelLine& {
        return pattern.Lines[static_cast<size_t>(line)].Channel[static_cast<size_t>(chan)];
    };
    bool finish = false;

    for (int tl = std::max(0, tc.fromLine); tl <= std::min(tc.toLine, vt::MaxPatternLength - 1) && !finish; tl++) {
        const vt::ChannelLine& cl = chanLine(tl);
        const int note = cl.Note;
        if (lastNote == -3 || note >= 0)
            lastNote = note;
        if (lastNote == -3 && note < 0)
            lastNote = baseNote;

        if (tc.ornament && cl.Ornament > 0) {
            srcOrnamentNum = cl.Ornament;
            srcOrnament = tc.srcVtm->Ornaments[static_cast<size_t>(srcOrnamentNum)].get();
            srcOrnamentLine = 0;
        }
        // the nearest ornament above (C# kept looking and took the first)
        if (tc.ornament && srcOrnamentNum == 0 && tl > 0)
            for (int j = tl - 1; j >= 0; j--)
                if (chanLine(j).Ornament > 0) {
                    srcOrnamentNum = chanLine(j).Ornament;
                    srcOrnament = tc.srcVtm->Ornaments[static_cast<size_t>(srcOrnamentNum)].get();
                    srcOrnamentLine = 0;
                    break;
                }
        if (!srcOrnament)
            srcOrnamentNum = 0;

        // 4xx: ornament offset
        if (tc.ornament && srcOrnament && cl.AdditionalCommand.Number == 4) {
            srcOrnamentLine = cl.AdditionalCommand.Parameter;
            if (srcOrnamentLine >= srcOrnament->Length)
                srcOrnamentLine = std::max(0, srcOrnament->Length - 1);
        }

        // Bxx: speed (the C# looked back for parameter == 0xB)
        if (cl.AdditionalCommand.Number == 0xB)
            trackSpeed = cl.AdditionalCommand.Parameter;
        if (trackSpeed == 0 && tl > 0)
            for (int j = tl - 1; j >= 0; j--)
                if (chanLine(j).AdditionalCommand.Number == 0xB) {
                    trackSpeed = chanLine(j).AdditionalCommand.Parameter;
                    break;
                }
        if (trackSpeed == 0)
            trackSpeed = tc.srcVtm->InitialDelay;

        for (int i = 0; i < trackSpeed; i++) {
            int tmpNote = lastNote;
            if (tc.ornament && srcOrnament)
                tmpNote += srcOrnament->Offsets[static_cast<size_t>(srcOrnamentLine)];
            SetNote(tmpNote, ornamentLine, false);
            if (tc.ornament && srcOrnament) {
                srcOrnamentLine++;
                if (srcOrnamentLine >= srcOrnament->Length)
                    srcOrnamentLine = 0;
            }
            ornamentLine++;
            if (ornamentLine == MaxLen) {
                r.message = "Maximum Ornament Length Reached";
                finish = true;
                break;
            }
        }
    }

    vt::Ornament& o = validate();
    o.Length = std::clamp(ornamentLine, 1, MaxLen);
    if (o.Loop >= o.Length)
        o.Loop = o.Length - 1;
    r.redraw = true;
}

// --- keys ------------------------------------------------------------------

SamOrnRequests OrnamentEditor::KeyDown(const KeyEvent& e)
{
    if (!vtm_)
        return {};
    begin();
    SamOrnRequests r = keyDown(e);
    commit(r);
    return r;
}

SamOrnRequests OrnamentEditor::keyDown(const KeyEvent& e)
{
    SamOrnRequests r;
    const bool shift = e.mods.shift, ctrl = e.mods.control, alt = e.mods.alt;
    const bool none = !shift && !ctrl && !alt;
    const char c = KeyChar(e);
    const int cc = CharCount();

    if (ctrl && !alt) {
        if (c == 'c' && !shift) {
            copyToBuffer(false, r);
            return r;
        }
        if (c == 'x' && !shift) {
            snap_.reset();
            return Cut();
        }
        if (c == 'v' && !shift) {
            pasteFromBuffer(r);
            return r;
        }
        if (c == 'z' || c == 'y') {
            snap_.reset();
            return (c == 'z' && !shift) ? Undo() : Redo();
        }
    }

    const bool incr = e.key == Key::NumpadPlus || c == '=';
    const bool decr = e.key == Key::NumpadMinus || c == '-';
    if (incr || decr) {
        if (!ShownOrnament())
            return r;
        int step = 1;
        if (shift && ctrl)
            step = 5;
        else if (shift)
            step = 3;
        else if (ctrl)
            step = 12;
        if (decr)
            step = -step;
        if (isSelecting)
            for (int i = selectionStart; i <= selectionEnd; i++)
                stepValue(i, step);
        else
            stepValue(CurrentLine(), step);
        r.redraw = true;
        return r;
    }

    // (C#: "KeyCode < D0 && KeyCode > D9", never true, so a number went on
    // being typed across other keys)
    if (!none || !(c >= '0' && c <= '9'))
        inputNumber = 0;

    if (alt && c >= '1' && c <= '8') {
        octave = c - '0';
        testLine.testOct = octave;
        r.octaveChanged = true;
        return r;
    }

    if (toneShiftAsNote && NoteKey(e) != -3 && shift && !ctrl && !alt) {
        if (!borrowedSampleLine_) {
            SetNote(NoteKey(e), CurrentLine(), true);
            // C#'s hack: the sample test line plays the note (with ornament 0)
            vt::Line& l1 = vtm_->ReservedPattern.Lines[1];
            const vt::Line& l0 = vtm_->ReservedPattern.Lines[0];
            savedSampleTestLine_ = l1.Channel[0];
            l1.Channel[0] = l0.Channel[0];
            l1.Channel[0].Ornament = 0;
            if (const vt::Ornament* o = ShownOrnament())
                l1.Channel[0].Note = static_cast<int8_t>(l0.Channel[0].Note + o->Offsets[static_cast<size_t>(CurrentLine())]);
            borrowedSampleLine_ = true;
            borrowKey_ = std::string(1, c);
            r.playTestLine = 1;
            r.redraw = true;
        }
        return r;
    }

    if (none) {
        switch (e.key) {
        case Key::PageDown:
            cursorY = Rows() - 1;
            r.redraw = true;
            return r;
        case Key::PageUp:
            cursorY = 0;
            r.redraw = true;
            return r;
        case Key::Home:
            cursorX = 0;
            r.redraw = true;
            return r;
        case Key::End:
            cursorX = (columnCount - 1) * cc;
            r.redraw = true;
            return r;
        case Key::Down:
            selectionOff(r);
            moveDown();
            r.redraw = true;
            return r;
        case Key::Up:
            selectionOff(r);
            moveUp();
            r.redraw = true;
            return r;
        case Key::Left:
            if (cursorX > 0) {
                selectionOff(r);
                cursorX -= cc;
            } else if (shownFrom > 0) {
                selectionOff(r);
                shownFrom = std::max(0, shownFrom - Rows());
            }
            r.redraw = true;
            return r;
        case Key::Right:
            if (cursorX < (columnCount - 1) * cc) {
                selectionOff(r);
                cursorX += cc;
            } else if (shownFrom < MaxLen - LineCount()) {
                selectionOff(r);
                shownFrom = std::min(shownFrom + Rows(), MaxLen - LineCount());
            }
            r.redraw = true;
            return r;
        case Key::Space:
            toggleSign(0, r);
            return r;
        case Key::Delete: {
            if (isSelecting) {
                clearSelection(r);
                return r;
            }
            vt::Ornament& o = validate();
            const int ll = o.Length, ii = CurrentLine();
            if (o.Length > 0 && ii < ll - 1) {
                o.Length--;
                if (o.Loop > ii)
                    o.Loop--;
            }
            // (C# moved only the lines up to 63)
            for (int ff = ii; ff < MaxLen - 1; ff++)
                o.Offsets[static_cast<size_t>(ff)] = o.Offsets[static_cast<size_t>(ff + 1)];
            o.Offsets[MaxLen - 1] = 0;
            r.redraw = true;
            return r;
        }
        case Key::Insert: {
            vt::Ornament& o = validate();
            const int ll = o.Length, ii = CurrentLine();
            if (ll < MaxLen && ii <= ll) {
                o.Length++;
                if (o.Loop >= ii)
                    o.Loop++;
            }
            for (int ff = MaxLen - 2; ff >= ii; ff--)
                o.Offsets[static_cast<size_t>(ff + 1)] = o.Offsets[static_cast<size_t>(ff)];
            r.redraw = true;
            return r;
        }
        default:
            break;
        }
        if (c >= '0' && c <= '9') {
            int nm = inputNumber * 10 + (c - '0');
            if (nm > 96)
                nm = c - '0';
            inputNumber = nm;
            vt::Ornament& o = validate();
            const int i = CurrentLine();
            o.Offsets[static_cast<size_t>(i)] =
                static_cast<int8_t>(o.Offsets[static_cast<size_t>(i)] < 0 ? -inputNumber : inputNumber);
            r.redraw = true;
            return r;
        }
        if (c == '`') {
            r.focusTestLine = true;
            return r;
        }
        if (NoteKey(e) >= 0) {
            validate().Offsets[static_cast<size_t>(CurrentLine())] = static_cast<int8_t>(NoteKey(e));
            r.redraw = true;
        }
        return r;
    }

    // Ctrl+Shift+note: the offset is the note + 12 (unreachable in the C#)
    if (ctrl && shift && !alt && NoteKey(e) >= -2) {
        const int n = NoteKey(e) + 12;
        if (n >= 0 && n <= 96) {
            validate().Offsets[static_cast<size_t>(CurrentLine())] = static_cast<int8_t>(n);
            r.redraw = true;
        }
        return r;
    }

    if (ctrl) {
        switch (e.key) {
        case Key::PageDown:
        case Key::End:
            selectionOff(r);
            cursorY = Rows() - 1;
            cursorX = (columnCount - 1) * cc;
            shownFrom = std::max(0, MaxLen - LineCount());
            r.redraw = true;
            return r;
        case Key::PageUp:
        case Key::Home:
            selectionOff(r);
            cursorY = cursorX = shownFrom = 0;
            r.redraw = true;
            return r;
        case Key::Insert:
            copyToBuffer(false, r);
            return r;
        default:
            break;
        }
        if (c == 'a') {
            validate();
            if (!isSelecting) {
                selectionStart = 0;
                selectionEnd = MaxLen - 1;
                isSelecting = true;
            } else
                isSelecting = false;
            r.redraw = true;
        }
        return r;
    }

    if (shift) {
        switch (e.key) {
        case Key::Home: {
            vt::Ornament& o = validate();
            const int ii = CurrentLine();
            if (o.Length > 0 && ii < o.Length)
                o.Loop = ii;
            r.redraw = r.lengthLoopChanged = true;
            return r;
        }
        case Key::End: {
            vt::Ornament& o = validate();
            const int ii = CurrentLine();
            o.Length = ii + 1;
            if (o.Loop >= o.Length)
                o.Loop = ii;
            r.redraw = r.lengthLoopChanged = true;
            return r;
        }
        case Key::Insert:
            pasteFromBuffer(r);
            return r;
        case Key::Down:
        case Key::Up:
            if (!isSelecting) {
                selectionStart = selectionEnd = CurrentLine();
                isSelecting = true;
            }
            if (e.key == Key::Down) {
                moveDown();
                selectionEnd = CurrentLine();
            } else {
                moveUp();
                selectionStart = CurrentLine();
            }
            if (selectionEnd < selectionStart)
                std::swap(selectionStart, selectionEnd);
            r.redraw = true;
            return r;
        case Key::Left:
        case Key::Right:
            isLineTesting = true;
            testLine.cursorX = 8;
            return r;
        default:
            break;
        }
        if (e.key != Key::Character)
            return r;
        isLineTesting = true;
        testLine.cursorX = 8;
        r.Merge(testLine.KeyDown(e));
        return r;
    }
    return r;
}

SamOrnRequests OrnamentEditor::KeyUp(const KeyEvent& e)
{
    SamOrnRequests r;
    if (borrowedSampleLine_ && KeyChar(e) != 0 && borrowKey_ == std::string(1, KeyChar(e))) {
        vtm_->ReservedPattern.Lines[1].Channel[0] = savedSampleTestLine_;
        borrowedSampleLine_ = false;
        r.stopTestLine = true;
    }
    // (In the C# a Shift+note's key-up was dropped here, so the note held.)
    if (isLineTesting && (testLine.IsKeyPressed(e) || !e.mods.shift)) {
        r.stopTestLine = true;
        testLine.Leave();
        isLineTesting = false;
    }
    return r;
}

SamOrnRequests OrnamentEditor::TestLineKeyDown(const KeyEvent& e)
{
    if (!vtm_)
        return {};
    SamOrnRequests r = testLine.KeyDown(e);
    if (testLine.forwardToEditor)
        r.Merge(KeyDown(e));
    return r;
}

SamOrnRequests OrnamentEditor::TestLineKeyUp(const KeyEvent& e) { return testLine.KeyUp(e); }

SamOrnRequests OrnamentEditor::TestLineClick(int col, const Modifiers& mods) { return testLine.Click(col, mods); }

// --- mouse -----------------------------------------------------------------

bool OrnamentEditor::validCell(int x1, int y1) const
{
    const int cc = CharCount();
    const int x2 = x1 % cc;
    return y1 >= 0 && y1 < Rows() && x1 >= 3 + XShift() && x1 < columnCount * cc - 1 && !(x2 == 0 || x2 == 7);
}

SamOrnRequests OrnamentEditor::Mouse(const MouseCell& m)
{
    SamOrnRequests r;
    if (!vtm_)
        return r;
    const int cc = CharCount();
    const int x1 = m.col, y1 = m.row;
    const int c = (x1 >= 0 ? x1 / cc : 0) * Rows() + y1;
    const int lineNum = std::clamp(shownFrom + c, 0, MaxLen - 1);

    switch (m.type) {
    case MouseEvent::Type::Press: {
        if (!dragUndo_) {
            begin();
            dragUndo_ = true;
        }
        const bool left = m.button == MouseButton::Left, right = m.button == MouseButton::Right;
        if (left)
            leftDown_ = true;
        if (right)
            rightDown_ = true;
        inputNumber = 0;
        if (right && !loopStarted_) {
            clickStartLine_ = lineNum;
            clickMouseY_ = m.y;
        }
        if (validCell(x1, y1)) {
            if (left) {
                cursorX = (x1 / cc) * cc;
                cursorY = y1;
            }
            if ((m.mods.shift || m.mods.control) && left && !isSelecting) {
                selectionStart = selectionEnd = lineNum;
                clickStartLine_ = lineNum;
                clickMouseY_ = m.y;
                leftMouse_ = true;
            }
            if (right)
                rightMouse_ = true;
        }
        selectionOff(r);
        r.redraw = true;
        break;
    }
    case MouseEvent::Type::Move: {
        if (!leftDown_ && !rightDown_)
            break;
        bool accept = m.y <= clickMouseY_ - 8 || m.y >= clickMouseY_ + 8;
        if (rightDown_ && accept) {
            if (loopStarted_) {
                vt::Ornament& o = validate();
                const int lo = std::min(clickStartLine_, lineNum), hi = std::max(clickStartLine_, lineNum);
                o.Length = hi + 1;
                o.Loop = lo;
                isSelecting = false;
                r.redraw = r.lengthLoopChanged = true;
            }
            loopStarted_ = true;
        }
        if (validCell(x1, y1)) {
            const bool sel = leftDown_ && (m.mods.shift || m.mods.control);
            if (sel && !isSelecting && !leftMouse_) {
                selectionStart = selectionEnd = lineNum;
                clickStartLine_ = lineNum;
                clickMouseY_ = m.y;
                leftMouse_ = true;
                accept = false;
            }
            if (sel && (clickStartLine_ == selectionStart || clickStartLine_ == selectionEnd) && accept &&
                leftMouse_) {
                isSelecting = true;
                selectionStart = std::min(clickStartLine_, lineNum);
                selectionEnd = std::max(clickStartLine_, lineNum);
                r.redraw = true;
            }
        }
        break;
    }
    case MouseEvent::Type::Release: {
        if (validCell(x1, y1) && rightMouse_ && !loopStarted_ && m.button == MouseButton::Right) {
            cursorX = (x1 / cc) * cc;
            cursorY = y1;
            // a right click changes the sign
            vt::Ornament* o = ShownOrnament();
            if (o && lineNum < o->Length && o->Offsets[static_cast<size_t>(lineNum)] != 0)
                o->Offsets[static_cast<size_t>(lineNum)] = static_cast<int8_t>(-o->Offsets[static_cast<size_t>(lineNum)]);
            r.redraw = true;
        }
        if (m.button == MouseButton::Left)
            leftDown_ = false;
        if (m.button == MouseButton::Right)
            rightDown_ = false;
        if (!leftDown_ && !rightDown_) {
            leftMouse_ = rightMouse_ = loopStarted_ = false;
            inputNumber = 0;
            if (dragUndo_) {
                dragUndo_ = false;
                commit(r);
            }
        }
        break;
    }
    case MouseEvent::Type::Wheel:
        if (m.wheelDelta > 0 && shownFrom > 0) {
            shownFrom--;
            r.redraw = true;
        } else if (m.wheelDelta < 0 && shownFrom < MaxLen - LineCount()) {
            shownFrom++;
            r.redraw = true;
        }
        break;
    }
    return r;
}

// --- commands -------------------------------------------------------------

SamOrnRequests OrnamentEditor::Copy()
{
    SamOrnRequests r;
    copyToBuffer(false, r);
    return r;
}

SamOrnRequests OrnamentEditor::CopyAll()
{
    SamOrnRequests r;
    copyToBuffer(true, r);
    return r;
}

SamOrnRequests OrnamentEditor::Cut()
{
    SamOrnRequests r;
    if (!vtm_ || !isSelecting)
        return r;
    begin();
    const int start = selectionStart, end = selectionEnd;
    copyToBuffer(false, r);
    vt::Ornament& o = validate();
    o.Loop = 0;
    o.Length = 1;
    selectionStart = start;
    selectionEnd = end;
    isSelecting = true;
    clearSelection(r);
    commit(r);
    return r;
}

SamOrnRequests OrnamentEditor::Paste()
{
    SamOrnRequests r;
    if (!vtm_)
        return r;
    begin();
    pasteFromBuffer(r);
    commit(r);
    return r;
}

SamOrnRequests OrnamentEditor::PasteWhole()
{
    SamOrnRequests r;
    const LastClipboard last = SamOrnClipboard::Get().last;
    if (!vtm_ || last == LastClipboard::None || last == LastClipboard::Samples)
        return r;
    begin();
    validate();
    clearShown();
    pasteFromBuffer(r);
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests OrnamentEditor::Clear()
{
    SamOrnRequests r;
    if (!vtm_ || !ShownOrnament())
        return r;
    begin();
    clearShown();
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests OrnamentEditor::SetLength(int length)
{
    SamOrnRequests r;
    isSelecting = false;
    if (!vtm_ || (!ShownOrnament() && length == 1))
        return r;
    begin();
    vt::Ornament& o = validate();
    length = std::clamp(length, 1, MaxLen);
    if (length != o.Length) {
        o.Length = length;
        if (o.Loop >= o.Length)
            o.Loop = o.Length - 1;
    }
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests OrnamentEditor::SetLoop(int loop)
{
    SamOrnRequests r;
    isSelecting = false;
    vt::Ornament* o = ShownOrnament();
    if (!vtm_ || !o)
        return r;
    begin();
    if (loop != o->Loop && loop >= 0 && loop < o->Length)
        o->Loop = loop;
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests OrnamentEditor::SetToneShiftAsNote(bool on)
{
    SamOrnRequests r;
    toneShiftAsNote = on;
    r.redraw = true;
    return r;
}

SamOrnRequests OrnamentEditor::SetOctave(int o)
{
    SamOrnRequests r;
    if (o >= 1 && o <= 8) {
        octave = o;
        testLine.testOct = o;
        r.octaveChanged = true;
    }
    return r;
}

SamOrnRequests OrnamentEditor::Preview()
{
    const vt::Ornament* o = ShownOrnament();
    if (!o || (o->Length == 1 && o->Offsets[0] == 0))
        return {};
    return testLine.PlayCurrentNote();
}

SamOrnRequests OrnamentEditor::MidiNoteOn(int note)
{
    SamOrnRequests r;
    if (!vtm_ || note < 0 || note >= 96)
        return r;
    isLineTesting = true;
    testLine.Leave();
    testLine.cursorX = 8;
    r = testLine.MidiOn(note);
    currentMidiNote_ = note;
    return r;
}

SamOrnRequests OrnamentEditor::MidiNoteOff(int note)
{
    SamOrnRequests r;
    if (currentMidiNote_ != note)
        return r;
    testLine.Leave();
    isLineTesting = false;
    r.stopTestLine = true;
    return r;
}

// --- files -------------------------------------------------------------------

std::string OrnamentEditor::FormatVto(const vt::Ornament* ornament)
{
    std::ostringstream ss;
    ss << "[Ornament]\r\n";
    if (!ornament) {
        ss << "L0\r\n";
        return ss.str();
    }
    for (int i = 0; i < ornament->Length; i++) {
        if (i == ornament->Loop)
            ss << 'L';
        ss << static_cast<int>(ornament->Offsets[static_cast<size_t>(i)]);
        if (i < ornament->Length - 1)
            ss << ',';
    }
    ss << "\r\n";
    return ss.str();
}

bool OrnamentEditor::ParseVto(const std::string& text, vt::Ornament& ornament)
{
    std::istringstream ss(text);
    std::string line;
    bool found = false;
    while (std::getline(ss, line)) {
        line = vt::Helpers::Trim(line);
        if (!found) {
            found = Lower(line) == "[ornament]";
            continue;
        }
        vt::Ornament o;
        if (!vt::Ornament::RecognizeOrnamentString(line, o))
            return false;
        ornament = o;
        return true;
    }
    return false;
}

bool OrnamentEditor::LoadFile(const std::string& path, std::string& error, SamOrnRequests* requests, int index)
{
    if (!vtm_) {
        error = "No module";
        return false;
    }
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "File \"" + path + "\" Is Not Found.";
        return false;
    }
    std::ostringstream buf;
    buf << f.rdbuf();
    vt::Ornament o;
    if (!ParseVto(buf.str(), o)) {
        error = Lower(buf.str()).find("[ornament]") == std::string::npos ? "Ornament Data Not Found"
                                                                         : "Bad File Structure";
        return false;
    }
    if (index == -1) {
        SamOrnRequests r;
        begin();
        validate() = o;
        cursorX = cursorY = shownFrom = 0;
        isSelecting = false;
        commit(r);
        r.redraw = r.lengthLoopChanged = true;
        if (requests)
            requests->Merge(r);
    } else if (index >= 0 && index < vt::VTM::OrnamentSlots)
        vtm_->Ornaments[static_cast<size_t>(index)] = std::make_unique<vt::Ornament>(o);
    return true;
}

SamOrnRequests OrnamentEditor::PreviewFile(const std::string& path, std::string& error)
{
    if (!LoadFile(path, error, nullptr, vt::PreviewOrnamentIndex))
        return {};
    testLine.preview = true;
    return testLine.PlayCurrentNote();
}

bool OrnamentEditor::SaveFile(const std::string& path, std::string& error) const
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) {
        error = "Cannot write \"" + path + "\"";
        return false;
    }
    f << FormatVto(ShownOrnament());
    return static_cast<bool>(f);
}


SamOrnRequests OrnamentEditor::Replace(int index, const vt::Ornament& value, bool undoable)
{
    SamOrnRequests r;
    if (!vtm_ || index < 1)
        return r;
    if (index != ornamentIndex_)
        r.Merge(SetOrnamentIndex(index));
    if (undoable)
        begin();
    validate() = value;
    if (undoable)
        commit(r);
    r.modified = r.redraw = r.lengthLoopChanged = true;
    return r;
}


// --- swap and pack (the ornaments grid's menu) --------------------------------

// C# ChildForm.SwapOrnaments: the two slots and the numbers in the patterns.
void OrnamentEditor::swapSlots(int a, int b)
{
    for (const int i : {a, b})
        if (!vtm_->Ornaments[static_cast<size_t>(i)])
            vtm_->Ornaments[static_cast<size_t>(i)] = std::make_unique<vt::Ornament>(EmptyOrnament());
    std::swap(vtm_->Ornaments[static_cast<size_t>(a)], vtm_->Ornaments[static_cast<size_t>(b)]);
    for (auto& p : vtm_->Patterns) {
        if (!p)
            continue;
        for (auto& line : p->Lines)
            for (auto& c : line.Channel) {
                if (c.Ornament == a)
                    c.Ornament = static_cast<uint8_t>(b);
                else if (c.Ornament == b)
                    c.Ornament = static_cast<uint8_t>(a);
            }
    }
}

void OrnamentEditor::pushSwaps(std::vector<std::pair<int, int>> swaps, SamOrnRequests& r)
{
    copiedOrnament = -1;
    if (swaps.empty())
        return;
    const vt::Ornament* shown = ShownOrnament();
    const vt::Ornament cur = shown ? *shown : EmptyOrnament();
    const Cursor c{cursorX, cursorY, shownFrom};
    undo_.resize(undoPos_);
    undo_.push_back({ornamentIndex_, cur, cur, c, c, std::move(swaps)});
    if (undo_.size() > 500)
        undo_.erase(undo_.begin());
    undoPos_ = undo_.size();
    isSelecting = false;
    r.modified = r.redraw = r.lengthLoopChanged = true;
}

void OrnamentEditor::replaySwaps(const UndoEntry& u, bool undo, SamOrnRequests& r)
{
    if (!vtm_)
        return;
    auto lock = vt::WaveOutAPI::LockAudio();
    if (undo)
        for (auto it = u.swaps.rbegin(); it != u.swaps.rend(); ++it)
            swapSlots(it->first, it->second);
    else
        for (const auto& [a, b] : u.swaps)
            swapSlots(a, b);
    isSelecting = false;
    r.modified = r.redraw = r.lengthLoopChanged = true;
}

SamOrnRequests OrnamentEditor::Swap(int a, int b)
{
    SamOrnRequests r;
    if (!vtm_ || a < 1 || b < 1 || a > 31 || b > 31 || a == b)
        return r;
    auto lock = vt::WaveOutAPI::LockAudio();
    swapSlots(a, b);
    pushSwaps({{a, b}}, r);
    return r;
}

SamOrnRequests OrnamentEditor::SwapWithCopied() { return Swap(copiedOrnament, ornamentIndex_); }

SamOrnRequests OrnamentEditor::Pack()
{
    SamOrnRequests r;
    if (!vtm_)
        return r;
    auto lock = vt::WaveOutAPI::LockAudio();
    std::vector<std::pair<int, int>> swaps;
    for (;;) {
        int kz = 0;  // the first empty one
        for (int i = 1; i < 32; i++)
            if (vt::VTModule::IsOrnamentEmpty(*vtm_, i)) {
                kz = i;
                break;
            }
        if (kz == 0)
            break;
        int knz = 0;  // the first used one after it
        for (int i = kz + 1; i < 32; i++)
            if (!vt::VTModule::IsOrnamentEmpty(*vtm_, i)) {
                knz = i;
                break;
            }
        if (knz == 0)
            break;
        swapSlots(kz, knz);
        swaps.emplace_back(kz, knz);
    }
    pushSwaps(std::move(swaps), r);
    r.redraw = true;
    return r;
}

SamOrnRequests OrnamentEditor::CutAll()
{
    SamOrnRequests r = CopyAll();
    r.Merge(Clear());
    return r;
}
} // namespace editor
