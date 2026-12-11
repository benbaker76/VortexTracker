#include "editor/SampleEditor.h"

#include <vt/AY.h>
#include <vt/Helpers.h>
#include <vt/Main.h>
#include <vt/Ornament.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace editor {

namespace {

constexpr int MaxLen = vt::MaxSampleLength;

bool InRange(int v, int lo, int hi) { return v >= lo && v <= hi; }

std::string Lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::vector<std::string> SplitLines(const std::string& text)
{
    std::vector<std::string> lines;
    std::string cur;
    for (size_t i = 0; i < text.size(); i++) {
        const char c = text[i];
        if (c == '\r' || c == '\n') {
            lines.push_back(cur);
            cur.clear();
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n')
                i++;
        } else
            cur += c;
    }
    if (!cur.empty())
        lines.push_back(cur);
    return lines;
}

bool ReadFile(const std::string& path, std::string& text)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    text = ss.str();
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF)
        text.erase(0, 3);
    return true;
}

// The C# saved a sample's ticks all on one line (VTM.SaveSample); its own
// loader then read only the first. Such a line is split back into ticks
// where "TNE +" (masks or dots, a space, the tone's sign) starts one.
std::vector<std::string> SplitTicks(const std::string& line)
{
    std::vector<std::string> out;
    auto isMask = [&](size_t i) {
        if (i + 4 >= line.size())
            return false;
        const char a = line[i], b = line[i + 1], c = line[i + 2], sign = line[i + 4];
        return (a == 'T' || a == 't' || a == '.') && (b == 'N' || b == 'n' || b == '.') &&
               (c == 'E' || c == 'e' || c == '.') && line[i + 3] == ' ' && (sign == '+' || sign == '-');
    };
    size_t start = std::string::npos;
    for (size_t i = 0; i < line.size(); i++)
        if (isMask(i)) {
            if (start != std::string::npos)
                out.push_back(line.substr(start, i - start));
            start = i;
            i += 3;
        }
    if (start != std::string::npos)
        out.push_back(line.substr(start));
    if (out.empty())
        out.push_back(line);
    return out;
}

uint16_t NoteFreq(vt::NoteTableType table, int note)
{
    if (note < 0 || note >= 96)
        return 0;
    return static_cast<uint16_t>(vt::VTModule::GetNoteFreq(table, note));
}

} // namespace

SampleEditor::SampleEditor()
{
    testLine.onBaseNoteChanged = [this](int note) { RecalcBaseNote(note); };
    testLine.onSampleNumber = [this](int index) { SetSampleIndex(index); };
}

void SampleEditor::SetModule(vt::VTM* vtm)
{
    vtm_ = vtm;
    testLine.vtm = vtm;
    cursorX = cursorY = shownFrom = 0;
    isSelecting = isColSelecting = false;
    ClearUndo();
    if (vtm_)
        sampleIndex_ = std::clamp<int>(vtm_->ReservedPattern.Lines[1].Channel[0].Sample, 1, 31);
}

SamOrnRequests SampleEditor::SetSampleIndex(int index)
{
    SamOrnRequests r;
    index = std::clamp(index, 1, 31);
    if (index != sampleIndex_) {
        isSelecting = false;
        sampleIndex_ = index;
        if (vtm_) {
            vtm_->ReservedPattern.Lines[1].Channel[0].Sample = static_cast<uint8_t>(index);
            vtm_->ReservedPattern.Lines[0].Channel[0].Sample = static_cast<uint8_t>(index);
        }
        shownFrom = cursorX = cursorY = 0;
        r.indexChanged = true;
        r.lengthLoopChanged = true;
    }
    r.redraw = true;
    return r;
}

vt::Sample* SampleEditor::ShownSample() const
{
    return vtm_ ? vtm_->Samples[static_cast<size_t>(sampleIndex_)].get() : nullptr;
}

vt::Sample& SampleEditor::validate()
{
    vt::Sample::ValidateSample(sampleIndex_, *vtm_);
    return *vtm_->Samples[static_cast<size_t>(sampleIndex_)];
}

int SampleEditor::Lines() const { return std::clamp(lineCount, 1, MaxLen); }

bool SampleEditor::IsColSelected(int col, int line) const
{
    return isColSelecting && col >= colSel.fromColumn && col <= colSel.toColumn && line >= colSel.fromLine &&
           line <= colSel.toLine;
}

int SampleEditor::CaretWidth() const
{
    if (cursorX == 5)
        return 3;
    if (cursorX == 11 || cursorX == 14)
        return 2;
    return 1;
}

int SampleEditor::DetectSampleColumn(int x)
{
    if (x == 0)
        return 1;
    if (x == 1)
        return 2;
    if (x == 2)
        return 3;
    if (x >= 4 && x <= 8)
        return 4;
    if (x >= 10 && x <= 17)
        return 5;
    if (x >= 19 && x <= 36)
        return 6;
    return 0;
}

// --- undo ----------------------------------------------------------------

void SampleEditor::begin()
{
    snapIndex_ = sampleIndex_;
    snapCursor_ = {cursorX, cursorY, shownFrom};
    const vt::Sample* s = ShownSample();
    snap_ = s ? *s : vt::Sample();
}

void SampleEditor::commit(SamOrnRequests& r)
{
    if (!snap_)
        return;
    vt::Sample before = *snap_;
    snap_.reset();
    if (!vtm_ || snapIndex_ != sampleIndex_)
        return;
    const vt::Sample* s = ShownSample();
    const vt::Sample after = s ? *s : vt::Sample();
    if (SameSample(before, after))
        return;
    undo_.resize(undoPos_);
    undo_.push_back({sampleIndex_, before, after, snapCursor_, {cursorX, cursorY, shownFrom}, {}});
    if (undo_.size() > 500)
        undo_.erase(undo_.begin());
    undoPos_ = undo_.size();
    r.modified = true;
    r.redraw = true;
    if (before.Length != after.Length || before.Loop != after.Loop)
        r.lengthLoopChanged = true;
}

void SampleEditor::ClearUndo()
{
    undo_.clear();
    undoPos_ = 0;
}

void SampleEditor::restore(const vt::Sample& s, const Cursor& c, int index, SamOrnRequests& r)
{
    if (!vtm_)
        return;
    if (index != sampleIndex_) {
        r.Merge(SetSampleIndex(index));
        r.indexChanged = true;
    }
    validate() = s;
    cursorX = c.x;
    cursorY = c.y;
    shownFrom = c.shownFrom;
    isSelecting = isColSelecting = false;
    r.redraw = r.modified = r.lengthLoopChanged = true;
}

SamOrnRequests SampleEditor::Undo()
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

SamOrnRequests SampleEditor::Redo()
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

void SampleEditor::selectionOff(SamOrnRequests& r)
{
    if (isSelecting || isColSelecting)
        r.redraw = true;
    isSelecting = false;
    isColSelecting = false;
}

void SampleEditor::resetVolumeBuf()
{
    volumeL_.fill(0);
    volumeR_.fill(0);
}

void SampleEditor::clearShownSample()
{
    if (!ShownSample())
        return;
    *ShownSample() = vt::Sample();
    cursorY = 0;
    shownFrom = 0;
}

void SampleEditor::moveDown(bool clearSelection)
{
    if (clearSelection) {
        isSelecting = isColSelecting = false;
    }
    if (cursorY < Lines() - 1)
        cursorY++;
    else if (shownFrom < MaxLen - Lines())
        shownFrom++;
}

void SampleEditor::moveUp(bool clearSelection)
{
    if (clearSelection) {
        isSelecting = isColSelecting = false;
    }
    if (cursorY > 0)
        cursorY--;
    else if (shownFrom > 0)
        shownFrom--;
}

void SampleEditor::moveLeft()
{
    if (cursorX > 0) {
        if (cursorX == 4 || cursorX == 10 || cursorX == 19)
            cursorX -= 2;
        else if (cursorX == 8 || cursorX == 14 || cursorX == 17)
            cursorX -= 3;
        else
            cursorX--;
    }
}

void SampleEditor::moveRight()
{
    if (cursorX < 20) {
        cursorX++;
        if (cursorX == 3 || cursorX == 9 || cursorX == 13 || cursorX == 16 || cursorX == 18)
            cursorX++;
        else if (cursorX == 6)
            cursorX = 8;
        else if (cursorX == 12)
            cursorX = 14;
        else if (cursorX == 15)
            cursorX = 17;
    }
}

void SampleEditor::SetNote(int note, int line, int volume, bool calcOctave, bool setTone)
{
    if (!vtm_ || note == -1 || note == -3 || line < 0 || line >= MaxLen)
        return;
    vt::Sample& s = validate();
    vt::SampleTick& t = s.Ticks[static_cast<size_t>(line)];

    if (note == -2) {  // R--
        t.Mixer_Ton = t.Mixer_Noise = t.Envelope_Enabled = false;
        t.AddToTone = 0;
        t.Ton_Accumulation = t.Amplitude_Sliding = t.Amplitude_Slide_Up = false;
        t.Envelope_or_Noise_Accumulation = false;
        t.Add_to_Envelope_or_Noise = 0;
        if (line > 0)
            t.Amplitude = s.Ticks[static_cast<size_t>(line - 1)].Amplitude;
        return;
    }

    if (calcOctave)
        note += (octave - 1) * 12;
    if (static_cast<unsigned>(note) >= 96)
        return;

    uint16_t freqAccum = 0;
    const uint16_t noteFreq = NoteFreq(vtm_->NoteTable, note);
    const uint16_t baseFreq = NoteFreq(vtm_->NoteTable, vtm_->ReservedPattern.Lines[1].Channel[0].Note);
    for (int i = 0; i < line; i++)
        if (s.Ticks[static_cast<size_t>(i)].Ton_Accumulation)
            freqAccum = static_cast<uint16_t>(freqAccum + s.Ticks[static_cast<size_t>(i)].AddToTone);

    // (C# cast this to an sbyte, so only shifts up to +-127 survived.)
    t.AddToTone = static_cast<int16_t>(noteFreq - baseFreq - freqAccum);
    if (setTone)
        t.Mixer_Ton = true;
    if (volume > 0)
        t.Amplitude = static_cast<uint8_t>(volume);
}

void SampleEditor::RecalcBaseNote(int newBaseNote)
{
    vt::Sample* s = ShownSample();
    if (!recalcTones || !s || !vtm_)
        return;
    const int oldNote = vtm_->ReservedPattern.Lines[1].Channel[0].Note;
    if (oldNote < 0 || newBaseNote < 0 || newBaseNote >= 96)
        return;
    const int delta = NoteFreq(vtm_->NoteTable, newBaseNote) - NoteFreq(vtm_->NoteTable, oldNote);

    int from, to;
    if (isSelecting) {
        from = selectionStart;
        to = selectionEnd;
    } else if (isColSelecting && colSel.fromColumn <= 4 && colSel.toColumn >= 4) {
        from = colSel.fromLine;
        to = colSel.toLine;
    } else {
        from = 0;
        to = s->Length - 1;
    }
    for (int line = std::max(0, from); line <= std::min(to, MaxLen - 1); line++)
        s->Ticks[static_cast<size_t>(line)].AddToTone =
            static_cast<int16_t>(s->Ticks[static_cast<size_t>(line)].AddToTone - delta);
}

// --- toggles and numbers ---------------------------------------------------

void SampleEditor::doToggle(Toggle n, SamOrnRequests& r)
{
    selectionOff(r);
    const vt::Sample* shown = ShownSample();
    const int l = shown ? shown->Length : 1;
    const int i = CurrentLine();
    if (i >= l)
        return;
    vt::SampleTick& t = validate().Ticks[static_cast<size_t>(i)];

    switch (n) {
    case Toggle::MixTone: t.Mixer_Ton = !t.Mixer_Ton; break;
    case Toggle::MixNoise: t.Mixer_Noise = !t.Mixer_Noise; break;
    case Toggle::MaskEnv: t.Envelope_Enabled = !t.Envelope_Enabled; break;
    case Toggle::SgnTone:
        if (!toneShiftAsNote)
            t.AddToTone = static_cast<int16_t>(-t.AddToTone);
        break;
    case Toggle::SgnToneP:
        if (!toneShiftAsNote)
            t.AddToTone = static_cast<int16_t>(std::abs(t.AddToTone));
        break;
    case Toggle::SgnToneM:
        if (!toneShiftAsNote)
            t.AddToTone = static_cast<int16_t>(-std::abs(t.AddToTone));
        break;
    case Toggle::SgnNoise: t.Add_to_Envelope_or_Noise = Ns(-t.Add_to_Envelope_or_Noise); break;
    case Toggle::SgnNoiseP: t.Add_to_Envelope_or_Noise = Ns(std::abs(t.Add_to_Envelope_or_Noise)); break;
    case Toggle::SgnNoiseM: t.Add_to_Envelope_or_Noise = Ns(-std::abs(t.Add_to_Envelope_or_Noise)); break;
    case Toggle::AccTone: t.Ton_Accumulation = !t.Ton_Accumulation; break;
    case Toggle::AccNoise: t.Envelope_or_Noise_Accumulation = !t.Envelope_or_Noise_Accumulation; break;
    case Toggle::AccVol:
        if (!t.Amplitude_Sliding) {
            t.Amplitude_Sliding = true;
            t.Amplitude_Slide_Up = false;
        } else if (!t.Amplitude_Slide_Up)
            t.Amplitude_Slide_Up = true;
        else
            t.Amplitude_Sliding = false;
        break;
    case Toggle::AccVolP:
        t.Amplitude_Sliding = true;
        t.Amplitude_Slide_Up = true;
        break;
    case Toggle::AccVolM:
        t.Amplitude_Sliding = true;
        t.Amplitude_Slide_Up = false;
        break;
    case Toggle::AccVol_: t.Amplitude_Sliding = false; break;
    case Toggle::AccTone_: t.Ton_Accumulation = false; break;
    case Toggle::AccNoise_: t.Envelope_or_Noise_Accumulation = false; break;
    case Toggle::AccToneA: t.Ton_Accumulation = true; break;
    case Toggle::AccNoiseA: t.Envelope_or_Noise_Accumulation = true; break;
    }
    r.redraw = true;
}

void SampleEditor::doToggleSpace(SamOrnRequests& r)
{
    selectionOff(r);
    if (toneShiftAsNote && InRange(cursorX, 4, 7))
        return;
    switch (cursorX) {
    case 0: doToggle(Toggle::MixTone, r); break;
    case 1: doToggle(Toggle::MixNoise, r); break;
    case 2: doToggle(Toggle::MaskEnv, r); break;
    case 4: case 5: case 6: case 7: doToggle(Toggle::SgnTone, r); break;
    case 8: doToggle(Toggle::AccTone, r); break;
    case 10: case 11: case 12: case 13: case 14: case 15: doToggle(Toggle::SgnNoise, r); break;
    case 17: doToggle(Toggle::AccNoise, r); break;
    case 19: case 20: doToggle(Toggle::AccVol, r); break;
    default: break;
    }
}

void SampleEditor::doToggleAccA(SamOrnRequests& r)
{
    selectionOff(r);
    if (toneShiftAsNote && InRange(cursorX, 4, 7))
        return;
    if (InRange(cursorX, 4, 8))
        doToggle(Toggle::AccToneA, r);
    else if (InRange(cursorX, 10, 17))
        doToggle(Toggle::AccNoiseA, r);
}

void SampleEditor::doNumber(Number n, SamOrnRequests& r)
{
    if (toneShiftAsNote && InRange(cursorX, 4, 7))
        return;
    selectionOff(r);
    const vt::Sample* shown = ShownSample();
    const int l = shown ? shown->Length : 1;
    const int i = CurrentLine();
    if (i >= l)
        return;
    vt::SampleTick& t = validate().Ticks[static_cast<size_t>(i)];
    switch (n) {
    case Number::Tone:
        t.AddToTone = static_cast<int16_t>(t.AddToTone < 0 ? -inputNumber : inputNumber);
        break;
    case Number::Noise:
        t.Add_to_Envelope_or_Noise = t.Add_to_Envelope_or_Noise < 0 ? Ns(-inputNumber) : Ns(inputNumber);
        break;
    case Number::NoiseAbs: t.Add_to_Envelope_or_Noise = Ns(inputNumber); break;
    case Number::Vol: t.Amplitude = static_cast<uint8_t>(inputNumber); break;
    }
    r.redraw = true;
}

void SampleEditor::doDigit(int n, SamOrnRequests& r)
{
    selectionOff(r);
    if (toneShiftAsNote && InRange(cursorX, 4, 8))
        return;

    int nm;
    if (vt::Main::DecBaseNoiseOn && (cursorX == 10 || cursorX == 11 || cursorX == 14 || cursorX == 17))
        nm = inputNumber * 10 + n;
    else
        nm = inputNumber * 16 + n;

    switch (cursorX) {
    case 4: case 5: case 6: case 7: case 8:
        if (nm > 0xFFF)
            nm = n;
        inputNumber = nm;
        doNumber(Number::Tone, r);
        break;
    case 10: case 11:
        if (nm > 0x10)
            nm = n;
        inputNumber = nm;
        doNumber(Number::Noise, r);
        break;
    case 14: case 17:
        if (nm > 0x1F)
            nm = n;
        inputNumber = nm;
        doNumber(Number::NoiseAbs, r);
        break;
    case 19: case 20: {
        if (nm > 0xF)
            nm = n;
        inputNumber = nm;
        vt::Sample& s = validate();
        if (s.Length <= CurrentLine())
            s.Length = static_cast<uint8_t>(CurrentLine() + 1);
        doNumber(Number::Vol, r);
        break;
    }
    default: break;
    }
}

// --- increase / decrease (+ / -) --------------------------------------------

void SampleEditor::increaseCols(const Modifiers& mods, SamOrnRequests& r)
{
    vt::Sample* s = ShownSample();
    if (!s)
        return;
    bool shiftVol = true;
    ColumnSelection range = colSel;
    if (isSelecting) {
        range.fromLine = selectionStart;
        range.toLine = selectionEnd;
        range.fromColumn = 4;
        range.toColumn = 6;
    }
    if (!isSelecting && !isColSelecting) {
        range.fromLine = range.toLine = CurrentLine();
        range.fromColumn = range.toColumn = DetectSampleColumn(cursorX);
        shiftVol = false;
    }
    for (int i = 0; i < MaxLen; i++)
        if (volumeR_[static_cast<size_t>(i)] == 0xF)
            return;

    for (int line = std::max(0, range.fromLine); line <= std::min(range.toLine, MaxLen - 1); line++) {
        vt::SampleTick& t = s->Ticks[static_cast<size_t>(line)];
        for (int col = range.fromColumn; col <= range.toColumn; col++) {
            switch (col) {
            case 4: {
                int v = t.AddToTone + (mods.shift ? 32 : mods.control ? 64 : 1);
                v = static_cast<int16_t>(v);
                if (std::abs(v) > 0xFFF)
                    v &= 0xFFF;
                t.AddToTone = static_cast<int16_t>(v);
                break;
            }
            case 5:
                if (t.Add_to_Envelope_or_Noise < 31)
                    t.Add_to_Envelope_or_Noise++;
                break;
            case 6: {
                int& lb = volumeL_[static_cast<size_t>(line)];
                int& rb = volumeR_[static_cast<size_t>(line)];
                if (t.Amplitude == 0xF && !shiftVol)
                    break;
                if (t.Amplitude == 0 && lb < 0)
                    lb++;
                else if (t.Amplitude == 0xF) {
                    if (rb < 0xF)
                        rb++;
                } else
                    t.Amplitude++;
                break;
            }
            default: break;
            }
        }
    }
    r.redraw = true;
}

void SampleEditor::decreaseCols(const Modifiers& mods, SamOrnRequests& r)
{
    vt::Sample* s = ShownSample();
    if (!s)
        return;
    ColumnSelection range = colSel;
    if (isSelecting) {
        range.fromLine = selectionStart;
        range.toLine = selectionEnd;
        range.fromColumn = 4;
        range.toColumn = 6;
    }
    if (!isSelecting && !isColSelecting) {
        range.fromLine = range.toLine = CurrentLine();
        range.fromColumn = range.toColumn = DetectSampleColumn(cursorX);
    }
    for (int i = 0; i < MaxLen; i++)
        if (volumeL_[static_cast<size_t>(i)] == -0xF)
            return;

    for (int line = std::max(0, range.fromLine); line <= std::min(range.toLine, MaxLen - 1); line++) {
        vt::SampleTick& t = s->Ticks[static_cast<size_t>(line)];
        for (int col = range.fromColumn; col <= range.toColumn; col++) {
            switch (col) {
            case 4: {
                int v = t.AddToTone - (mods.shift ? 32 : mods.control ? 64 : 1);
                v = static_cast<int16_t>(v);
                if (std::abs(v) > 0xFFF)
                    v &= 0xFFF;
                t.AddToTone = static_cast<int16_t>(v);
                break;
            }
            case 5:
                if (t.Add_to_Envelope_or_Noise > -31)
                    t.Add_to_Envelope_or_Noise--;
                break;
            case 6: {
                // (C# passed overflow = true here, even for a single line)
                int& lb = volumeL_[static_cast<size_t>(line)];
                int& rb = volumeR_[static_cast<size_t>(line)];
                if (t.Amplitude == 0xF && rb > 0)
                    rb--;
                else if (t.Amplitude == 0) {
                    if (lb > -0xF)
                        lb--;
                } else
                    t.Amplitude--;
                break;
            }
            default: break;
            }
        }
    }
    r.redraw = true;
}

void SampleEditor::clearCols(SamOrnRequests& r)
{
    vt::Sample* s = ShownSample();
    if (!s)
        return;
    for (int line = std::max(0, colSel.fromLine); line <= std::min(colSel.toLine, MaxLen - 1); line++) {
        vt::SampleTick& t = s->Ticks[static_cast<size_t>(line)];
        for (int col = colSel.fromColumn; col <= colSel.toColumn; col++) {
            switch (col) {
            case 1: t.Mixer_Ton = false; break;
            case 2: t.Mixer_Noise = false; break;
            case 3: t.Envelope_Enabled = false; break;
            case 4:
                t.AddToTone = 0;
                t.Ton_Accumulation = false;
                break;
            case 5:
                t.Add_to_Envelope_or_Noise = 0;
                t.Envelope_or_Noise_Accumulation = false;
                break;
            case 6:
                t.Amplitude = 0;
                t.Amplitude_Sliding = t.Amplitude_Slide_Up = false;
                break;
            default: break;
            }
        }
    }
    r.redraw = true;
}

// --- clipboard ---------------------------------------------------------

void SampleEditor::copyToBuffer(bool all, SamOrnRequests& r)
{
    if (!vtm_ || (!all && !isSelecting && !isColSelecting))
        return;
    copiedSample = sampleIndex_;  // C# Samples.CopiedSample (never set there)
    SamOrnClipboard& clip = SamOrnClipboard::Get();
    clip.last = LastClipboard::Samples;
    vt::Sample& s = validate();
    if (!vt::Main::BuffSample)
        vt::Main::InitBuffSample();

    if (isColSelecting) {
        clip.sampleColumns.sample = s;
        clip.sampleColumns.fromColumn = colSel.fromColumn;
        clip.sampleColumns.toColumn = colSel.toColumn;
        clip.sampleColumns.fromLine = colSel.fromLine;
        clip.sampleColumns.toLine = colSel.toLine;
        clip.sampleColumns.ready = true;
        isColSelecting = false;
        *vt::Main::BuffSample = s;
        vt::Main::BuffSample->Loop = 0;
        vt::Main::BuffSample->Length = 63;
        r.redraw = true;
        return;
    }

    clip.sampleColumns.ready = false;
    int start, length;
    if (all) {
        length = s.Length;
        start = 0;
    } else {
        start = selectionStart;
        length = selectionEnd - selectionStart + 1;
    }
    length = std::min(length, MaxLen);

    // (C# copied length + 1 ticks, past the end of a whole-sample selection)
    for (int ff = 0; ff < length && ff + start < MaxLen; ff++)
        vt::Main::BuffSample->Ticks[static_cast<size_t>(ff)] = s.Ticks[static_cast<size_t>(ff + start)];

    if (all || length == MaxLen) {
        vt::Main::BuffSample->Loop = s.Loop;
        vt::Main::BuffSample->Length = s.Length;
    } else {
        vt::Main::BuffSample->Loop = 0;
        vt::Main::BuffSample->Length = static_cast<uint8_t>(length);
    }
    selectionOff(r);
    r.redraw = true;
}

void SampleEditor::pasteFromBuffer(bool all, SamOrnRequests& r)
{
    SamOrnClipboard& clip = SamOrnClipboard::Get();
    if (!vtm_)
        return;
    if (clip.last == LastClipboard::Tracks) {
        pastePattern(r);
        return;
    }
    if (clip.last == LastClipboard::Ornaments) {
        pasteOrnament(r);
        return;
    }

    if (clip.sampleColumns.ready) {
        const SampleColumnCopy& c = clip.sampleColumns;
        vt::Sample& s = validate();
        int srcLine = c.fromLine;
        const int cur = CurrentLine();
        for (int line = cur; line <= cur + c.toLine - c.fromLine && line < MaxLen; line++, srcLine++) {
            if (srcLine < 0 || srcLine >= MaxLen)
                continue;
            const vt::SampleTick& src = c.sample.Ticks[static_cast<size_t>(srcLine)];
            vt::SampleTick& dst = s.Ticks[static_cast<size_t>(line)];
            for (int col = c.fromColumn; col <= c.toColumn; col++) {
                switch (col) {
                case 1: dst.Mixer_Ton = src.Mixer_Ton; break;
                case 2: dst.Mixer_Noise = src.Mixer_Noise; break;
                case 3: dst.Envelope_Enabled = src.Envelope_Enabled; break;
                case 4:
                    dst.AddToTone = src.AddToTone;
                    dst.Ton_Accumulation = src.Ton_Accumulation;
                    break;
                case 5:
                    dst.Envelope_or_Noise_Accumulation = src.Envelope_or_Noise_Accumulation;
                    dst.Add_to_Envelope_or_Noise = src.Add_to_Envelope_or_Noise;
                    break;
                case 6:
                    dst.Amplitude = src.Amplitude;
                    dst.Amplitude_Sliding = src.Amplitude_Sliding;
                    dst.Amplitude_Slide_Up = src.Amplitude_Slide_Up;
                    break;
                default: break;
                }
            }
            if (s.Length < line + 1)
                s.Length = static_cast<uint8_t>(line + 1);
        }
        r.redraw = true;
        return;
    }

    if (!vt::Main::BuffSample)
        return;
    vt::Sample& s = validate();
    int ii = CurrentLine();
    if (all) {
        ii = 0;
        clearShownSample();
    }
    const vt::Sample& b = *vt::Main::BuffSample;
    for (int ff = 0; ff < b.Length; ff++)
        if (ff + ii < MaxLen) {
            s.Ticks[static_cast<size_t>(ff + ii)] = b.Ticks[static_cast<size_t>(ff)];
            if (ff + ii >= s.Length)
                s.Length = static_cast<uint8_t>(ff + ii + 1);
        }
    if (b.Loop != 0 && ii + b.Loop < s.Length)
        s.Loop = static_cast<uint8_t>(ii + b.Loop);
    selectionOff(r);
    r.redraw = true;
}

void SampleEditor::pasteOrnament(SamOrnRequests& r)
{
    if (!vtm_ || !vt::Main::BuffOrnament)
        return;
    validate();
    int line = CurrentLine();
    const int baseNote = vtm_->ReservedPattern.Lines[1].Channel[0].Note;
    const vt::Ornament& o = *vt::Main::BuffOrnament;
    for (int i = 0; i < o.Length; i++) {
        SetNote(baseNote + o.Offsets[static_cast<size_t>(i)], line, 0xF, false, true);
        line++;
        if (line == MaxLen) {
            r.message = "Maximum Sample Length Reached";
            break;
        }
    }
    vt::Sample& s = validate();
    s.Length = static_cast<uint8_t>(std::clamp(line, 1, MaxLen));
    if (s.Loop >= s.Length)
        s.Loop = static_cast<uint8_t>(s.Length - 1);
    r.redraw = true;
}

// C# PastePatternToSample: the copied track is played by the player, tick by
// tick, and each tick's tone, mixer, volume and noise/envelope shift becomes
// a sample line. The player is libvt's global one, so this is refused while
// something is playing; a copy of the source module is played (so stripping
// commands/ornaments leaves the original alone).
void SampleEditor::pastePattern(SamOrnRequests& r)
{
    const TracksCopy& tc = SamOrnClipboard::Get().tracks;
    if (!vtm_ || !tc.srcVtm || SamOrnClipboard::Get().last != LastClipboard::Tracks)
        return;
    if (vt::WaveOutAPI::IsPlaying) {
        r.message = "Stop Playing Before Pasting a Pattern Into a Sample";
        return;
    }
    if (!vt::AY::SoundChip[0]) {
        r.message = "The Sound Chip Is Not Initialised";
        return;
    }
    if (tc.patternIndex < 0 || tc.patternIndex >= vt::MaxPatternLength || !tc.srcVtm->Patterns[static_cast<size_t>(tc.patternIndex)])
        return;

    vt::VTM src(*tc.srcVtm);
    const int channel = std::clamp(tc.channel, 0, 2);
    vt::Pattern& pattern = *src.Patterns[static_cast<size_t>(tc.patternIndex)];

    if (!tc.command || !tc.ornament) {
        for (int i = 0; i < pattern.Length; i++) {
            vt::ChannelLine& cl = pattern.Lines[static_cast<size_t>(i)].Channel[static_cast<size_t>(channel)];
            if (!tc.command) {
                if (cl.AdditionalCommand.Number == 1 || cl.AdditionalCommand.Number == 6) {
                    cl.AdditionalCommand.Number = 0;
                    cl.AdditionalCommand.Parameter = 0;
                }
                cl.AdditionalCommand.Delay = 0;
            }
            if (!tc.ornament && cl.Ornament > 0)
                cl.Ornament = 0;
        }
    }

    validate();
    vt::Sample newSample = *ShownSample();
    int sampleLine = CurrentLine() - 1;
    const uint16_t baseFreq = NoteFreq(vtm_->NoteTable, vtm_->ReservedPattern.Lines[1].Channel[0].Note);
    const int toneBit = channel, noiseBit = channel + 3;

    {
        auto lock = vt::WaveOutAPI::LockAudio();
        const int savedChipCount = vt::AY::ChipCount;
        const auto savedModules = vt::AY::PlayingModule;
        const auto savedArgs = vt::VTModule::PlayArgs;
        vt::VTM* const savedVtm = vt::VTModule::VTM;
        const int savedChipIndex = vt::VTModule::ChipIndex;

        vt::AY::ChipCount = 1;
        vt::AY::PlayingModule = {&src, nullptr, nullptr};

        // ChildForm.RerollToLineNum(0, FromLine, FromLine == 0, srcVTM)
        vt::WaveOutAPI::InitForAllTypes(true);
        vt::VTModule::Module_SetPointer(&src, 0);
        vt::VTModule::Module_SetDelay(static_cast<int8_t>(src.InitialDelay));
        vt::VTModule::Module_SetCurrentPosition(0);
        vt::PlayArgs& pa = vt::VTModule::PlayArgs[0];
        bool zeroLine = tc.fromLine == 0;
        int guard = 0;
        if (tc.positionIndex > 0 && tc.positionIndex < src.Positions.Length) {
            vt::PlayLineResult res;
            do
                res = vt::VTModule::Module_PlayCurrentLine();
            while (res != vt::PlayLineResult::AllPatternsEnded && pa.PositionIndex != tc.positionIndex &&
                   ++guard < 1000000);
            zeroLine = false;
        }
        if (zeroLine && tc.fromLine == 0)
            vt::VTModule::Module_PlayCurrentLine();
        else if (tc.fromLine > 0) {
            guard = 0;
            vt::PlayLineResult res;
            do
                res = vt::VTModule::Module_PlayCurrentLine();
            while (res != vt::PlayLineResult::AllPatternsEnded && pa.LineIndex != tc.fromLine + 1 &&
                   ++guard < 1000000);
        }

        // One sample line per interrupt, until the player passes ToLine. (In
        // C# Pattern_PlayCurrentLine never said "line ended", so the paste ran
        // to the pattern's end or 64 lines whatever was selected.)
        bool initialized = false;
        int patternLine = tc.fromLine;
        for (;;) {
            sampleLine++;
            if (initialized) {
                const int before = pa.LineIndex;
                const vt::PlayLineResult res = vt::VTModule::Pattern_PlayCurrentLine();
                if (res == vt::PlayLineResult::PatternEnded)
                    break;
                if (pa.LineIndex != before)
                    patternLine = pa.LineIndex - 1;
                if (patternLine > tc.toLine)
                    break;
            }
            if (sampleLine >= MaxLen) {
                r.message = "Maximum Sample Length Reached";
                break;
            }

            const vt::AYRegisters& regs = vt::AY::SoundChip[0]->AYRegisters;
            const vt::ChannelParams& cp = pa.ChannelParams[static_cast<size_t>(channel)];
            const int curSample = src.ChannelStates[static_cast<size_t>(channel)].Sample;

            uint16_t freqAccum = 0;
            for (int i = 0; i < sampleLine; i++)
                if (newSample.Ticks[static_cast<size_t>(i)].Ton_Accumulation)
                    freqAccum = static_cast<uint16_t>(freqAccum + newSample.Ticks[static_cast<size_t>(i)].AddToTone);

            vt::SampleTick& t = newSample.Ticks[static_cast<size_t>(sampleLine)];
            t.AddToTone = static_cast<int16_t>(cp.Tone - baseFreq - freqAccum);
            t.Mixer_Ton = (regs.Mixer & (1 << toneBit)) == 0;
            t.Mixer_Noise = (regs.Mixer & (1 << noiseBit)) == 0;
            t.Amplitude = static_cast<uint8_t>(cp.Amplitude & 0xF);
            const vt::Sample* cs = curSample >= 0 && curSample < vt::VTM::SampleSlots
                                       ? src.Samples[static_cast<size_t>(curSample)].get()
                                       : nullptr;
            t.Envelope_Enabled = cs ? cs->Ticks[static_cast<size_t>(cp.SamplePrevPosition % MaxLen)].Envelope_Enabled
                                    : false;

            if (pattern.Lines[static_cast<size_t>(std::clamp(patternLine, 0, vt::MaxPatternLength - 1))]
                    .Channel[static_cast<size_t>(channel)]
                    .Note == -2) {
                t.Mixer_Ton = t.Mixer_Noise = false;
                t.AddToTone = 0;
            }
            if (!t.Mixer_Noise)
                t.Add_to_Envelope_or_Noise = pa.AddToEnv;
            else
                t.Add_to_Envelope_or_Noise = static_cast<int8_t>(pa.PT3Noise);

            initialized = true;
        }

        vt::AY::ChipCount = savedChipCount;
        vt::AY::PlayingModule = savedModules;
        vt::VTModule::PlayArgs = savedArgs;
        vt::VTModule::Module_SetPointer(savedVtm, savedChipIndex);
    }

    newSample.Length = static_cast<uint8_t>(std::clamp(sampleLine, 1, MaxLen));
    if (newSample.Loop >= newSample.Length)
        newSample.Loop = static_cast<uint8_t>(newSample.Length - 1);
    *ShownSample() = newSample;
    r.redraw = true;
}

void SampleEditor::ctrlShiftNote(const KeyEvent& e, SamOrnRequests& r)
{
    vt::Sample* s = ShownSample();
    const int nk = NoteKey(e);
    if (!s || nk < 0)
        return;
    const int ii = CurrentLine();
    const int base = vtm_->ReservedPattern.Lines[1].Channel[0].Note;
    const int target = nk + 12 * (testLine.testOct - 1);
    if (base < 0 || base >= 96 || target >= 96)
        return;
    const int f1 = NoteFreq(vtm_->NoteTable, base);
    const int f2 = NoteFreq(vtm_->NoteTable, target);
    if (InRange(cursorX, 4, 8)) {
        s->Ticks[static_cast<size_t>(ii)].AddToTone = static_cast<int16_t>(f2 - f1);
        r.redraw = true;
    } else if (InRange(cursorX, 10, 18)) {
        int envFreq = f2 - f1;
        if (envFreq >= 0) {
            envFreq = (f2 - f1 + 8) / 16;
            if (envFreq > 15)
                envFreq = 0;
        } else {
            envFreq = (f2 - f1 - 8) / 16;
            if (envFreq < -15)
                envFreq = 0;
        }
        s->Ticks[static_cast<size_t>(ii)].Add_to_Envelope_or_Noise = static_cast<int8_t>(envFreq);
        r.redraw = true;
    }
}

// --- keys ------------------------------------------------------------------

SamOrnRequests SampleEditor::KeyDown(const KeyEvent& e)
{
    if (!vtm_)
        return {};
    begin();
    SamOrnRequests r = keyDown(e);
    commit(r);
    return r;
}

SamOrnRequests SampleEditor::keyDown(const KeyEvent& e)
{
    SamOrnRequests r;
    const bool shift = e.mods.shift, ctrl = e.mods.control, alt = e.mods.alt;
    const bool none = !shift && !ctrl && !alt;
    const char c = KeyChar(e);

    // the Edit menu's shortcuts
    if (ctrl && !alt) {
        if (c == 'c' && !shift) {
            copyToBuffer(false, r);
            return r;
        }
        if (c == 'v' && !shift) {
            pasteFromBuffer(false, r);
            return r;
        }
        if ((c == 'z' && !shift) || (c == 'y' && !shift)) {
            snap_.reset();
            return c == 'z' ? Undo() : Redo();
        }
        if (c == 'z' && shift) {
            snap_.reset();
            return Redo();
        }
    }

    const bool incr = e.key == Key::NumpadPlus || c == '=';
    const bool decr = e.key == Key::NumpadMinus || c == '-';
    if (incr || decr) {
        if (toneShiftAsNote && InRange(cursorX, 4, 8))
            return r;
        if (!isColSelecting && !isSelecting)
            resetVolumeBuf();
        if (incr)
            increaseCols(e.mods, r);
        else
            decreaseCols(e.mods, r);
        return r;
    }

    if (isColSelecting && (e.key == Key::Backspace || e.key == Key::Delete)) {
        clearCols(r);
        return r;
    }

    if (!shift)
        testLine.Leave();

    if (alt && c >= '1' && c <= '8') {
        octave = c - '0';
        testLine.testOct = octave;
        r.octaveChanged = true;
        return r;
    }

    if (toneShiftAsNote && (cursorX == 4 || cursorX == 5) && NoteKey(e) != -3 && !shift && !ctrl && !alt) {
        SetNote(NoteKey(e), CurrentLine(), -1, true, false);
        r.redraw = true;
        return r;
    }

    const bool hexDigit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!none || !hexDigit)
        inputNumber = 0;

    if (none) {
        switch (e.key) {
        case Key::PageDown:
            if (cursorY < Lines() - 1)
                cursorY = Lines() - 1;
            else if (shownFrom < MaxLen - Lines())
                shownFrom = std::min(shownFrom + Lines(), MaxLen - Lines());
            r.redraw = true;
            return r;
        case Key::PageUp:
            if (cursorY > 0)
                cursorY = 0;
            else if (shownFrom > 0)
                shownFrom = std::max(0, shownFrom - Lines());
            r.redraw = true;
            return r;
        case Key::Home:
            cursorX = 0;
            r.redraw = true;
            return r;
        case Key::End:
            cursorX = 20;
            r.redraw = true;
            return r;
        case Key::Down:
            moveDown(true);
            r.redraw = true;
            return r;
        case Key::Up:
            moveUp(true);
            r.redraw = true;
            return r;
        case Key::Left:
            selectionOff(r);
            moveLeft();
            r.redraw = true;
            return r;
        case Key::Right:
            selectionOff(r);
            moveRight();
            r.redraw = true;
            return r;
        case Key::Delete: {
            vt::Sample& s = validate();
            const int ll = s.Length, ii = CurrentLine();
            if (s.Length > 0 && ii < ll - 1) {
                s.Length--;
                if (s.Loop > ii)
                    s.Loop--;
            }
            for (int ff = ii; ff < MaxLen - 1; ff++)
                s.Ticks[static_cast<size_t>(ff)] = s.Ticks[static_cast<size_t>(ff + 1)];
            s.Ticks[MaxLen - 1] = vt::SampleTick();
            r.redraw = true;
            return r;
        }
        case Key::Insert: {
            vt::Sample& s = validate();
            const int ll = s.Length, ii = CurrentLine();
            if (ll < MaxLen && ii <= ll) {
                s.Length++;
                if (s.Loop >= ii)
                    s.Loop++;
            }
            for (int ff = MaxLen - 2; ff >= ii; ff--)
                s.Ticks[static_cast<size_t>(ff + 1)] = s.Ticks[static_cast<size_t>(ff)];
            r.redraw = true;
            return r;
        }
        case Key::Space:
            doToggleSpace(r);
            return r;
        default:
            break;
        }
        switch (c) {
        case 't': doToggle(Toggle::MixTone, r); return r;
        case 'n': doToggle(Toggle::MixNoise, r); return r;
        case 'm': doToggle(Toggle::MaskEnv, r); return r;
        case '`': r.focusTestLine = true; return r;
        default: break;
        }
        if (c >= '0' && c <= '9')
            doDigit(c - '0', r);
        else if (c >= 'a' && c <= 'f') {
            if (!vt::Main::DecBaseNoiseOn || !(cursorX == 10 || cursorX == 11 || cursorX == 14 || cursorX == 17))
                doDigit(c - 'a' + 10, r);
        }
        return r;
    }

    // Ctrl+Shift+note (the C#'s branch for it came after Ctrl's and never ran)
    if (ctrl && shift && !alt && NoteKey(e) >= 0) {
        ctrlShiftNote(e, r);
        return r;
    }

    if (ctrl) {
        switch (e.key) {
        case Key::PageDown:
        case Key::End:
            selectionOff(r);
            cursorY = Lines() - 1;
            shownFrom = MaxLen - Lines();
            r.redraw = true;
            return r;
        case Key::PageUp:
        case Key::Home:
            selectionOff(r);
            cursorY = 0;
            shownFrom = 0;
            r.redraw = true;
            return r;
        case Key::Up:
        case Key::Down:
        case Key::Left:
        case Key::Right:
            isSelecting = false;
            if (!isColSelecting) {
                resetVolumeBuf();
                colSel.startLine = colSel.fromLine = colSel.toLine = CurrentLine();
                colSel.startColumn = colSel.fromColumn = colSel.toColumn = DetectSampleColumn(cursorX);
                isColSelecting = true;
            } else {
                // jumps between the column blocks
                if (InRange(cursorX, 4, 8) && e.key == Key::Left)
                    cursorX = 4;
                else if (InRange(cursorX, 4, 8) && e.key == Key::Right)
                    cursorX = 10;
                else if (InRange(cursorX, 10, 17) && e.key == Key::Left)
                    cursorX = 5;
                else if (InRange(cursorX, 10, 17) && e.key == Key::Right)
                    cursorX = 19;
                else if (InRange(cursorX, 19, 20) && e.key == Key::Right)
                    cursorX = 19;
                else if (InRange(cursorX, 19, 20) && e.key == Key::Left)
                    cursorX = 17;

                // then the plain arrow (C# called KeyDown again with Ctrl still
                // down, which recursed for ever)
                if (e.key == Key::Down)
                    moveDown(false);
                else if (e.key == Key::Up)
                    moveUp(false);
                else if (e.key == Key::Left)
                    moveLeft();
                else
                    moveRight();

                colSel.toLine = CurrentLine();
                colSel.toColumn = DetectSampleColumn(cursorX);
                if (colSel.startLine >= colSel.toLine) {
                    colSel.toLine = colSel.startLine;
                    colSel.fromLine = CurrentLine();
                }
                if (colSel.startLine < colSel.toLine) {
                    colSel.fromLine = colSel.startLine;
                    colSel.toLine = CurrentLine();
                }
                if (colSel.startColumn >= colSel.toColumn) {
                    const int i = colSel.toColumn;
                    colSel.toColumn = colSel.startColumn;
                    colSel.fromColumn = i;
                }
                if (colSel.startColumn < colSel.toColumn) {
                    const int i = colSel.toColumn;
                    colSel.fromColumn = colSel.startColumn;
                    colSel.toColumn = i;
                }
            }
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
        if (c == '6') {
            doToggleAccA(r);
            return r;
        }
        switch (e.key) {
        case Key::Home: {
            isColSelecting = false;
            vt::Sample& s = validate();
            const int ii = CurrentLine();
            if (s.Length > 0 && ii < s.Length)
                s.Loop = static_cast<uint8_t>(ii);
            r.redraw = r.lengthLoopChanged = true;
            return r;
        }
        case Key::End: {
            isColSelecting = false;
            vt::Sample& s = validate();
            const int ii = CurrentLine();
            s.Length = static_cast<uint8_t>(ii + 1);
            if (s.Loop >= s.Length)  // (C#: >, which left loop == length)
                s.Loop = static_cast<uint8_t>(ii);
            r.redraw = r.lengthLoopChanged = true;
            return r;
        }
        case Key::Insert:
            pasteFromBuffer(false, r);
            return r;
        case Key::Left:
        case Key::Right:
            isColSelecting = false;
            selectionStart = selectionEnd = CurrentLine();
            isSelecting = true;
            r.redraw = true;
            return r;
        case Key::Down:
        case Key::Up: {
            isColSelecting = false;
            if (!isSelecting) {
                resetVolumeBuf();
                selectionStart = selectionEnd = CurrentLine();
                isSelecting = true;
            }
            if (e.key == Key::Down) {
                moveDown(false);
                selectionEnd = CurrentLine();
            } else {
                moveUp(false);
                selectionStart = CurrentLine();
            }
            if (selectionEnd < selectionStart)
                std::swap(selectionStart, selectionEnd);
            r.redraw = true;
            return r;
        }
        default:
            break;
        }
        if (NoteKey(e) <= -2)
            return r;
        isLineTesting = true;
        testLine.cursorX = 8;
        r.Merge(testLine.KeyDown(e));
        return r;
    }
    return r;
}

SamOrnRequests SampleEditor::KeyUp(const KeyEvent& e)
{
    SamOrnRequests r;
    if (e.mods.shift && isLineTesting)
        r.Merge(testLine.KeyUp(e));
    if (!e.mods.shift && isLineTesting) {
        r.stopTestLine = true;
        testLine.Leave();
        isLineTesting = false;
    }
    return r;
}

SamOrnRequests SampleEditor::TestLineKeyDown(const KeyEvent& e)
{
    if (!vtm_)
        return {};
    begin();
    SamOrnRequests r = testLine.KeyDown(e);
    commit(r);
    if (testLine.forwardToEditor)
        r.Merge(KeyDown(e));
    return r;
}

SamOrnRequests SampleEditor::TestLineKeyUp(const KeyEvent& e) { return testLine.KeyUp(e); }

SamOrnRequests SampleEditor::TestLineClick(int col, const Modifiers& mods) { return testLine.Click(col, mods); }

// --- mouse -----------------------------------------------------------------

bool SampleEditor::drawOnSample(int curX, int curY, int lineNum, bool everywhere)
{
    if (lastCursorX_ == curX && lastCursorY_ == curY)
        return false;
    if (lineNum < 0 || lineNum >= MaxLen)
        return false;
    vt::Sample& s = validate();

    // SamplesVolMouse: the amplitude bars (x 21..36 = volume 0..15)
    bool changed = false;
    const int vol = curX - 21;
    if (vol >= 0 && vol <= 15 && s.Ticks[static_cast<size_t>(lineNum)].Amplitude != vol) {
        s.Ticks[static_cast<size_t>(lineNum)].Amplitude = static_cast<uint8_t>(vol);
        changed = true;
    }
    lastCursorX_ = curX;
    lastCursorY_ = curY;

    if (toneShiftAsNote && curX == 4)
        return changed;
    if (!everywhere && (curX == 8 || curX == 17 || curX == 20))
        return changed;

    vt::SampleTick& t = s.Ticks[static_cast<size_t>(lineNum)];
    if (drawOnlyT_) {
        t.Mixer_Ton = tneValue_;
        changed = true;
    } else if (drawOnlyN_) {
        t.Mixer_Noise = tneValue_;
        changed = true;
    } else if (drawOnlyE_) {
        t.Envelope_Enabled = tneValue_;
        changed = true;
    } else if (drawOnlyToneSign_) {
        if ((positiveSign_ && t.AddToTone < 0) || (!positiveSign_ && t.AddToTone > 0))
            t.AddToTone = static_cast<int16_t>(-t.AddToTone);
        changed = true;
    } else if (drawOnlyNoiseSign_) {
        if ((positiveSign_ && t.Add_to_Envelope_or_Noise < 0) || (!positiveSign_ && t.Add_to_Envelope_or_Noise > 0))
            t.Add_to_Envelope_or_Noise = static_cast<int8_t>(-t.Add_to_Envelope_or_Noise);
        changed = true;
    } else {
        switch (curX) {
        case 0: t.Mixer_Ton = !t.Mixer_Ton; changed = true; break;
        case 1: t.Mixer_Noise = !t.Mixer_Noise; changed = true; break;
        case 2: t.Envelope_Enabled = !t.Envelope_Enabled; changed = true; break;
        case 4: t.AddToTone = static_cast<int16_t>(-t.AddToTone); changed = true; break;
        case 8: t.Ton_Accumulation = !t.Ton_Accumulation; changed = true; break;
        case 10: t.Add_to_Envelope_or_Noise = Ns(-t.Add_to_Envelope_or_Noise); changed = true; break;
        case 17: t.Envelope_or_Noise_Accumulation = !t.Envelope_or_Noise_Accumulation; changed = true; break;
        case 20:
            changed = true;
            if (!t.Amplitude_Sliding) {
                t.Amplitude_Sliding = true;
                t.Amplitude_Slide_Up = false;
            } else if (!t.Amplitude_Slide_Up)
                t.Amplitude_Slide_Up = true;
            else
                t.Amplitude_Sliding = false;
            break;
        default: break;
        }
    }
    return changed;
}

void SampleEditor::mouseDown(const MouseCell& m, SamOrnRequests& r)
{
    const bool left = m.button == MouseButton::Left, right = m.button == MouseButton::Right;
    const bool shift = m.mods.shift, ctrl = m.mods.control;
    inputNumber = 0;
    validate();
    int x1 = m.col - 3;
    const int y1 = m.row;
    const int lineNum = shownFrom + y1;
    if (y1 < 0 || y1 >= Lines() || lineNum >= MaxLen)
        return;

    // A press ends the old selection first (C# deselected at the end, so a
    // Shift/Ctrl press over an old selection only started one on the move).
    if (left && (isSelecting || isColSelecting))
        selectionOff(r);

    if (x1 >= 0 && x1 <= 20 && !(x1 == 3 || x1 == 9 || x1 == 18)) {
        if (x1 >= 6 && x1 <= 7)
            x1 = 5;
        else if (x1 == 12)
            x1 = 11;
        else if (x1 == 13 || x1 == 15 || x1 == 16)
            x1 = 14;
        if (left || right) {
            cursorX = x1;
            cursorY = y1;
        }
    }

    if (shift && left && !isSelecting) {
        selectionStart = selectionEnd = lineNum;
        clickStartLine_ = lineNum;
        leftMouse_ = true;
        lastMouseY_ = m.y;
    }

    if (ctrl && left && !isSelecting) {
        const int i = DetectSampleColumn(x1);
        if (i == 0)
            return;
        colSel.fromLine = colSel.toLine = lineNum;
        colSel.fromColumn = colSel.toColumn = colSel.startColumn = i;
        clickStartLine_ = lineNum;
        leftMouse_ = true;
        lastMouseY_ = m.y;
    }

    if (right && !rightMouse_) {
        clickStartLine_ = lineNum;
        lastMouseY_ = m.y;
        rightMouse_ = true;
    }

    // drawing (C# drew with Shift/Ctrl held too, toggling cells while
    // selecting)
    if (left && !shift && !ctrl && !isSelecting) {
        lastCursorY_ = y1;
        drawOnSample(x1, y1, lineNum, true);
        const vt::SampleTick& t = ShownSample()->Ticks[static_cast<size_t>(lineNum)];
        if (x1 == 0) {
            tneValue_ = t.Mixer_Ton;
            drawOnlyT_ = true;
        } else if (x1 == 1) {
            tneValue_ = t.Mixer_Noise;
            drawOnlyN_ = true;
        } else if (x1 == 2) {
            tneValue_ = t.Envelope_Enabled;
            drawOnlyE_ = true;
        } else if (x1 == 4) {
            positiveSign_ = t.AddToTone >= 0;
            drawOnlyToneSign_ = true;
        } else if (x1 == 10) {
            positiveSign_ = t.Add_to_Envelope_or_Noise >= 0;
            drawOnlyNoiseSign_ = true;
        }
    }

    if (isSelecting || isColSelecting)
        selectionOff(r);
    r.redraw = true;
}

void SampleEditor::mouseMove(const MouseCell& m, SamOrnRequests& r)
{
    const bool left = leftDown_, right = rightDown_;
    const bool shift = m.mods.shift, ctrl = m.mods.control;
    const int x1 = m.col - 3;
    const int y1 = m.row;
    const int lineNum = std::clamp(shownFrom + y1, 0, MaxLen - 1);
    validate();

    bool accept = m.y <= lastMouseY_ - 8 || m.y >= lastMouseY_ + 8;

    if (shift && left && !leftMouse_) {
        selectionStart = selectionEnd = lineNum;
        clickStartLine_ = lineNum;
        lastMouseY_ = m.y;
        leftMouse_ = true;
        accept = false;
    }

    if (ctrl && left && !leftMouse_) {
        const int i = DetectSampleColumn(x1);
        if (i == 0)
            return;
        colSel.fromLine = colSel.toLine = lineNum;
        colSel.fromColumn = colSel.toColumn = colSel.startColumn = i;
        clickStartLine_ = lineNum;
        leftMouse_ = true;
        lastMouseY_ = m.y;
    }

    if (ctrl && left && leftMouse_) {
        if (!isColSelecting)
            resetVolumeBuf();
        isSelecting = false;
        isColSelecting = true;
        colSel.fromLine = std::min(clickStartLine_, lineNum);
        colSel.toLine = std::max(clickStartLine_, lineNum);
        const int i = DetectSampleColumn(x1);
        if (i != 0) {
            colSel.fromColumn = std::min(colSel.startColumn, i);
            colSel.toColumn = std::max(colSel.startColumn, i);
        }
        r.redraw = true;
    }

    if (shift && left && (clickStartLine_ == selectionStart || clickStartLine_ == selectionEnd) && accept &&
        leftMouse_) {
        if (!isSelecting)
            resetVolumeBuf();
        isSelecting = true;
        isColSelecting = false;
        selectionStart = std::min(clickStartLine_, lineNum);
        selectionEnd = std::max(clickStartLine_, lineNum);
        r.redraw = true;
    }

    // right drag: length and loop
    if (right && rightMouse_ && accept) {
        vt::Sample& s = validate();
        const int lo = std::min(clickStartLine_, lineNum), hi = std::max(clickStartLine_, lineNum);
        s.Length = static_cast<uint8_t>(hi + 1);
        s.Loop = static_cast<uint8_t>(std::min(lo, hi));
        isSelecting = false;
        r.redraw = r.lengthLoopChanged = true;
    }

    if (left && !shift && !ctrl) {
        inputNumber = 0;
        if (drawOnSample(x1, y1, shownFrom + y1, false))
            r.redraw = true;
    }

    // scroll while dragging past the edges
    if ((left || right) && y1 >= Lines() && shownFrom + Lines() < MaxLen) {
        shownFrom++;
        r.redraw = true;
    }
    if ((left || right) && y1 <= 0 && shownFrom > 0) {
        shownFrom--;
        r.redraw = true;
    }
}

void SampleEditor::wheel(const MouseCell& m, SamOrnRequests& r)
{
    inputNumber = 0;
    validate();
    if (m.wheelDelta < 0) {
        if (isColSelecting) {
            decreaseCols(m.mods, r);
            return;
        }
        if (shownFrom < MaxLen - Lines()) {
            shownFrom++;
            lastCursorY_ = 255;
            if (cursorY > 0)
                cursorY--;
            r.redraw = true;
        }
    } else if (m.wheelDelta > 0) {
        if (isColSelecting) {
            increaseCols(m.mods, r);
            return;
        }
        if (shownFrom > 0) {
            shownFrom--;
            lastCursorY_ = 255;
            if (cursorY < Lines() - 1)
                cursorY++;
            r.redraw = true;
        }
    }
}

SamOrnRequests SampleEditor::Mouse(const MouseCell& m)
{
    SamOrnRequests r;
    if (!vtm_)
        return r;
    switch (m.type) {
    case MouseEvent::Type::Press:
        if (!dragUndo_) {
            begin();
            dragUndo_ = true;
        }
        if (m.button == MouseButton::Left)
            leftDown_ = true;
        if (m.button == MouseButton::Right)
            rightDown_ = true;
        mouseDown(m, r);
        break;
    case MouseEvent::Type::Move:
        if (leftDown_ || rightDown_)
            mouseMove(m, r);
        break;
    case MouseEvent::Type::Release:
        if (m.button == MouseButton::Left)
            leftDown_ = false;
        if (m.button == MouseButton::Right)
            rightDown_ = false;
        if (!leftDown_ && !rightDown_) {
            rightMouse_ = leftMouse_ = false;
            lastCursorX_ = lastCursorY_ = -1;
            drawOnlyT_ = drawOnlyN_ = drawOnlyE_ = drawOnlyNoiseSign_ = drawOnlyToneSign_ = false;
            if (dragUndo_) {
                dragUndo_ = false;
                commit(r);
            }
        }
        break;
    case MouseEvent::Type::Wheel:
        begin();
        wheel(m, r);
        commit(r);
        break;
    }
    return r;
}

// --- commands ---------------------------------------------------------------

SamOrnRequests SampleEditor::Copy()
{
    SamOrnRequests r;
    if (vtm_)
        copyToBuffer(false, r);
    return r;
}

SamOrnRequests SampleEditor::CopyAll()
{
    SamOrnRequests r;
    if (vtm_)
        copyToBuffer(true, r);
    return r;
}

SamOrnRequests SampleEditor::Paste()
{
    SamOrnRequests r;
    if (!vtm_)
        return r;
    begin();
    pasteFromBuffer(false, r);
    commit(r);
    return r;
}

SamOrnRequests SampleEditor::PasteWhole()
{
    SamOrnRequests r;
    const LastClipboard last = SamOrnClipboard::Get().last;
    if (!vtm_ || last == LastClipboard::None)
        return r;
    begin();
    validate();
    clearShownSample();
    switch (last) {
    case LastClipboard::Samples: pasteFromBuffer(true, r); break;
    case LastClipboard::Ornaments: pasteOrnament(r); break;
    case LastClipboard::Tracks: pastePattern(r); break;
    default: break;
    }
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests SampleEditor::Cut()
{
    SamOrnRequests r = CopyAll();
    r.Merge(Clear());
    return r;
}

SamOrnRequests SampleEditor::Clear()
{
    SamOrnRequests r;
    if (!vtm_ || !ShownSample())
        return r;
    begin();
    clearShownSample();
    selectionOff(r);
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests SampleEditor::SetLength(int length)
{
    SamOrnRequests r;
    if (!vtm_ || (!ShownSample() && length == 1))
        return r;
    begin();
    isSelecting = false;
    vt::Sample& s = validate();
    length = std::clamp(length, 1, MaxLen);
    if (length != s.Length) {
        s.Length = static_cast<uint8_t>(length);
        if (s.Loop >= s.Length)
            s.Loop = static_cast<uint8_t>(s.Length - 1);
    }
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests SampleEditor::SetLoop(int loop)
{
    SamOrnRequests r;
    vt::Sample* s = ShownSample();
    if (!vtm_ || !s)
        return r;
    begin();
    isSelecting = false;
    if (loop != s->Loop && loop >= 0 && loop < s->Length)
        s->Loop = static_cast<uint8_t>(loop);
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests SampleEditor::Unloop(int count, bool calcSlides)
{
    SamOrnRequests r;
    vt::Sample* sp = ShownSample();
    if (!vtm_ || !sp)
        return r;
    isSelecting = false;
    vt::Sample& s = *sp;
    int nextLine = s.Length;
    const int lastLine = MaxLen - 1;
    const int loopLength = s.Length - s.Loop;
    if (nextLine > lastLine) {
        r.message = "Unloop is not possible because the sample has a maximum length.\nThere is nowhere to unloop.";
        return r;
    }
    begin();
    const bool tilTheEnd = count == 0;
    bool done = false;
    const int from = s.Loop, to = s.Length;
    do {
        for (int i = from; i < to; i++) {
            s.Ticks[static_cast<size_t>(nextLine)] = s.Ticks[static_cast<size_t>(i)];
            if (nextLine == lastLine) {
                s.Length = static_cast<uint8_t>(lastLine + 1);
                s.Loop = static_cast<uint8_t>(lastLine);
                done = true;
                break;
            }
            nextLine++;
        }
        if (!tilTheEnd && count == 1)
            done = true;
        else
            count--;
    } while (!done);

    if (!tilTheEnd && nextLine != lastLine) {
        s.Length = static_cast<uint8_t>(nextLine);
        s.Loop = static_cast<uint8_t>(nextLine - loopLength);
    }

    if (calcSlides) {
        int freqAccum = 0, noiseAccum = 0, amplitudeAccum = 0;
        for (int i = 0; i < s.Length; i++) {
            vt::SampleTick& t = s.Ticks[static_cast<size_t>(i)];
            int lineTone = static_cast<int16_t>(t.AddToTone + freqAccum);
            if (t.Ton_Accumulation)
                freqAccum = static_cast<int16_t>(freqAccum + t.AddToTone);
            if (lineTone > 0xFFF || lineTone < -0xFFF)
                lineTone &= 0xFFF;
            t.AddToTone = static_cast<int16_t>(lineTone);
            t.Ton_Accumulation = false;

            const int lineNoise = static_cast<int16_t>(t.Add_to_Envelope_or_Noise + noiseAccum);
            if (t.Envelope_or_Noise_Accumulation)
                noiseAccum = static_cast<int16_t>(noiseAccum + t.Add_to_Envelope_or_Noise);
            // (C# kept lineNoise & 31 unsigned; the loader's sign extension is used)
            t.Add_to_Envelope_or_Noise = Ns(lineNoise & 31);
            t.Envelope_or_Noise_Accumulation = false;

            int lineAmplitude = t.Amplitude;
            if (t.Amplitude_Sliding) {
                if (t.Amplitude_Slide_Up) {
                    if (amplitudeAccum < 15)
                        amplitudeAccum++;
                } else if (amplitudeAccum > -15)
                    amplitudeAccum--;
            }
            lineAmplitude = std::clamp(lineAmplitude + amplitudeAccum, 0, 15);
            t.Amplitude = static_cast<uint8_t>(lineAmplitude);
            t.Amplitude_Sliding = t.Amplitude_Slide_Up = false;
        }
    }
    commit(r);
    r.redraw = true;
    return r;
}

SamOrnRequests SampleEditor::SetToneShiftAsNote(bool on)
{
    SamOrnRequests r;
    toneShiftAsNote = on;
    r.redraw = true;
    return r;
}

SamOrnRequests SampleEditor::SetOctave(int o)
{
    SamOrnRequests r;
    if (o >= 1 && o <= 8) {
        octave = o;
        testLine.testOct = o;
        r.octaveChanged = true;
    }
    return r;
}

SamOrnRequests SampleEditor::Preview()
{
    if (!ShownSample())
        return {};
    return testLine.PlayCurrentNote();
}

SamOrnRequests SampleEditor::MidiNoteOn(int note)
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

SamOrnRequests SampleEditor::MidiNoteOff(int note)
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

std::string SampleEditor::FormatVts(const vt::Sample* sample)
{
    std::string s = "[Sample]\r\n";
    if (!sample)
        return s + "... +000_ +00_ 0_ L\r\n";
    for (int i = 0; i < sample->Length; i++) {
        s += vt::VTModule::GetSampleString(sample->Ticks[static_cast<size_t>(i)], false, false);
        if (i == sample->Loop)
            s += " L";
        s += "\r\n";
    }
    return s;
}

bool SampleEditor::ParseVts(const std::string& text, vt::Sample& sample)
{
    const std::vector<std::string> lines = SplitLines(text);
    size_t i = 0;
    while (i < lines.size() && Lower(vt::Helpers::Trim(lines[i])) != "[sample]")
        i++;
    if (i == lines.size())
        return false;
    std::vector<std::string> ticks;
    for (i++; i < lines.size(); i++) {
        const std::string l = vt::Helpers::Trim(lines[i]);
        if (l.empty() || l[0] == '[')
            break;
        for (const std::string& t : SplitTicks(l))
            ticks.push_back(t);
    }
    if (ticks.empty())
        return false;
    vt::Sample parsed;
    if (vt::Sample::LoadSampleDataTxt(ticks, parsed, false) != 0)
        return false;
    sample = parsed;
    return true;
}

bool SampleEditor::LoadFile(const std::string& path, std::string& error, SamOrnRequests* requests, int index)
{
    std::string text;
    if (!vtm_) {
        error = "No module";
        return false;
    }
    if (!ReadFile(path, text)) {
        error = "File \"" + path + "\" Is Not Found.";
        return false;
    }
    vt::Sample sample;
    if (!ParseVts(text, sample)) {
        error = Lower(text).find("[sample]") == std::string::npos ? "Sample Data Not Found" : "Bad File Structure";
        return false;
    }
    if (index == -1) {
        SamOrnRequests r;
        begin();
        validate() = sample;
        shownFrom = cursorX = cursorY = 0;
        isSelecting = isColSelecting = false;
        commit(r);
        r.redraw = r.lengthLoopChanged = true;
        if (requests)
            requests->Merge(r);
    } else if (index >= 0 && index < vt::VTM::SampleSlots)
        vtm_->Samples[static_cast<size_t>(index)] = std::make_unique<vt::Sample>(sample);
    return true;
}

SamOrnRequests SampleEditor::PreviewFile(const std::string& path, std::string& error)
{
    if (!LoadFile(path, error, nullptr, vt::PreviewSampleIndex))
        return {};
    testLine.preview = true;
    return testLine.PlayCurrentNote();
}

bool SampleEditor::SaveFile(const std::string& path, std::string& error) const
{
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) {
        error = "Cannot write \"" + path + "\"";
        return false;
    }
    f << FormatVts(ShownSample());
    return static_cast<bool>(f);
}


SamOrnRequests SampleEditor::Replace(int index, const vt::Sample& value, bool undoable)
{
    SamOrnRequests r;
    if (!vtm_ || index < 1)
        return r;
    if (index != sampleIndex_)
        r.Merge(SetSampleIndex(index));
    if (undoable)
        begin();
    validate() = value;
    if (undoable)
        commit(r);
    r.modified = r.redraw = r.lengthLoopChanged = true;
    return r;
}


// --- swap and pack (the samples grid's menu) --------------------------------

// C# ChildForm.SwapSamples: the two slots and the numbers in the patterns.
void SampleEditor::swapSlots(int a, int b)
{
    vt::Sample::ValidateSample(a, *vtm_);
    vt::Sample::ValidateSample(b, *vtm_);
    std::swap(vtm_->Samples[static_cast<size_t>(a)], vtm_->Samples[static_cast<size_t>(b)]);
    for (auto& p : vtm_->Patterns) {
        if (!p)
            continue;
        for (auto& line : p->Lines)
            for (auto& c : line.Channel) {
                if (c.Sample == a)
                    c.Sample = static_cast<uint8_t>(b);
                else if (c.Sample == b)
                    c.Sample = static_cast<uint8_t>(a);
            }
    }
}

void SampleEditor::pushSwaps(std::vector<std::pair<int, int>> swaps, SamOrnRequests& r)
{
    copiedSample = -1;
    if (swaps.empty())
        return;
    const vt::Sample* shown = ShownSample();
    const vt::Sample cur = shown ? *shown : vt::Sample();
    const Cursor c{cursorX, cursorY, shownFrom};
    undo_.resize(undoPos_);
    undo_.push_back({sampleIndex_, cur, cur, c, c, std::move(swaps)});
    if (undo_.size() > 500)
        undo_.erase(undo_.begin());
    undoPos_ = undo_.size();
    isSelecting = false;
    r.modified = r.redraw = r.lengthLoopChanged = true;
}

void SampleEditor::replaySwaps(const UndoEntry& u, bool undo, SamOrnRequests& r)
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

SamOrnRequests SampleEditor::Swap(int a, int b)
{
    SamOrnRequests r;
    if (!vtm_ || a < 1 || b < 1 || a > 31 || b > 31 || a == b)
        return r;
    auto lock = vt::WaveOutAPI::LockAudio();
    swapSlots(a, b);
    pushSwaps({{a, b}}, r);
    return r;
}

SamOrnRequests SampleEditor::SwapWithCopied() { return Swap(copiedSample, sampleIndex_); }

SamOrnRequests SampleEditor::Pack()
{
    SamOrnRequests r;
    if (!vtm_)
        return r;
    auto lock = vt::WaveOutAPI::LockAudio();
    std::vector<std::pair<int, int>> swaps;
    for (;;) {
        int kz = 0;  // the first empty one
        for (int i = 1; i < 32; i++)
            if (vt::VTModule::IsSampleEmpty(*vtm_, i)) {
                kz = i;
                break;
            }
        if (kz == 0)
            break;
        int knz = 0;  // the first used one after it
        for (int i = kz + 1; i < 32; i++)
            if (!vt::VTModule::IsSampleEmpty(*vtm_, i)) {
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
} // namespace editor
