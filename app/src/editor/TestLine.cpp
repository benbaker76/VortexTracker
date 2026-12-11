#include "editor/TestLine.h"

#include <vt/Constants.h>
#include <vt/Helpers.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>

#include <algorithm>

namespace editor {

namespace {

constexpr int ColTabs[] = {0, 5, 8, 12, 17, 22, 26, 31, 36, 40, 45, 49};

int ColTab(int i)
{
    int j = 0;
    while (j < 12 && i >= ColTabs[j])
        j++;
    return j - 1;
}

} // namespace

bool TestLine::ColSpace(int x)
{
    static constexpr int spaces[] = {4, 7, 11, 16, 21, 25, 30, 35, 39, 44};
    return std::find(std::begin(spaces), std::end(spaces), x) != std::end(spaces);
}

vt::Line* TestLine::Line() const
{
    return vtm ? &vtm->ReservedPattern.Lines[static_cast<size_t>(LineIndex())] : nullptr;
}

std::string TestLine::Text() const
{
    const vt::Line* line = Line();
    if (!line)
        return {};
    using vt::VTModule;
    const vt::ChannelLine& c = line->Channel[0];
    std::string s = VTModule::Int4DToStr(line->Envelope) + '|' + VTModule::Int2DToStr(line->Noise) + '|';
    s += VTModule::NoteToStr(c.Note) + ' ' + VTModule::SampToStr(c.Sample) + VTModule::Int1DToStr(c.Envelope) +
         VTModule::Int1DToStr(c.Ornament) + VTModule::Int1DToStr(c.Volume) + ' ' +
         VTModule::Int1DToStr(c.AdditionalCommand.Number) + VTModule::Int1DToStr(c.AdditionalCommand.Delay) +
         VTModule::Int2DToStr(c.AdditionalCommand.Parameter);
    return s;
}

std::string TestLine::keyId(const KeyEvent& e)
{
    if (e.key == Key::Character)
        return std::string(1, KeyChar(e));
    return "#" + std::to_string(static_cast<int>(e.key));
}

void TestLine::SetKeyPressed(const KeyEvent& e) { keyPressed_ = keyId(e); }
bool TestLine::IsKeyPressed(const KeyEvent& e) const { return !keyPressed_.empty() && keyPressed_ == keyId(e); }

void TestLine::DoAutoEnv(int lineIndex)
{
    if (!autoEnv || !vtm)
        return;
    vt::Line& line = vtm->ReservedPattern.Lines[static_cast<size_t>(lineIndex)];
    int n = line.Channel[0].Note;
    if (n < 0)
        return;
    const double f = vt::VTModule::GetNoteFreq(vtm->NoteTable, n);
    switch (line.Channel[0].Envelope) {
    case 8:
    case 12:
        n = static_cast<int>(vt::RoundHalfEven(f * autoEnv0 / autoEnv1 / 16.0));
        break;
    case 10:
    case 14:
        n = static_cast<int>(vt::RoundHalfEven(f * autoEnv0 / autoEnv1 / 32.0));
        break;
    default:
        return;
    }
    line.Envelope = static_cast<uint16_t>(n);
}

SamOrnRequests TestLine::PlayCurrentNote()
{
    SamOrnRequests r;
    vt::Line* line = Line();
    if (!line || line->Channel[0].Note < 0)
        return r;

    DoAutoEnv(LineIndex());
    r.redraw = true;

    if (preview) {
        // C# copied the line to "TestSample ? 1 : 2" but played 3 / 2: the
        // sample preview copy went to the wrong line. Copied where it is played.
        const int to = testSample ? 3 : 2;
        vt::Line& dst = vtm->ReservedPattern.Lines[static_cast<size_t>(to)];
        dst = *line;
        if (testSample)
            dst.Channel[0].Sample = vt::PreviewSampleIndex;
        else
            dst.Channel[0].Ornament = vt::PreviewOrnamentIndex;
        r.playTestLine = to;
    } else
        r.playTestLine = LineIndex();

    preview = false;
    return r;
}

SamOrnRequests TestLine::MidiOn(int note)
{
    SamOrnRequests r;
    vt::Line* line = Line();
    if (!line)
        return r;
    line->Channel[0].Note = static_cast<int8_t>(note);
    DoAutoEnv(LineIndex());
    currentMidiNote_ = note;
    r.redraw = true;
    r.playTestLine = LineIndex();
    return r;
}

SamOrnRequests TestLine::MidiOff(int note)
{
    SamOrnRequests r;
    if (currentMidiNote_ != note)
        return r;
    r.stopTestLine = true;
    keyPressed_.clear();
    return r;
}

SamOrnRequests TestLine::doNoteKey(const KeyEvent& e)
{
    SamOrnRequests r;
    vt::Line* line = Line();
    if (!line)
        return r;

    int note = editor::NoteKey(e);
    if (note <= -2)
        return r;
    // (MainForm.NoteKeys > 32, the numeric keypad's octave keys, are not
    // in editor::Key.)
    if (note >= 0)
        note += (testOct - 1) * 12;
    if (note >= 96)
        return r;

    // C#: Shift plays an octave up (and Ctrl+Shift, meant to play an octave
    // down, never got there).
    if (e.mods.shift && !e.mods.control) {
        if (note < 96 - 12)
            note += 12;
    } else if (e.mods.shift && e.mods.control) {
        if (note >= 12)
            note -= 12;
    }

    if (testSample && onBaseNoteChanged)
        onBaseNoteChanged(note);

    SetKeyPressed(e);
    line->Channel[0].Note = static_cast<int8_t>(note);
    DoAutoEnv(LineIndex());

    r.redraw = true;
    r.playTestLine = LineIndex();
    return r;
}

SamOrnRequests TestLine::doOtherKeys(const KeyEvent& e)
{
    SamOrnRequests r;
    vt::Line* line = Line();
    if (!line)
        return r;

    const int max = cursorX == 5 ? 1 : cursorX == 12 ? 31 : 15;
    const char c = KeyChar(e);
    int index;
    if (c >= '0' && c <= '9')
        index = c - '0';
    else if (c >= 'a' && c <= 'z')
        index = c - 'a' + 10;
    else
        return r;
    if (index < 0 || index > max)
        return r;

    SetKeyPressed(e);
    vt::ChannelLine& ch = line->Channel[0];

    switch (cursorX) {
    // (C# cast the envelope period to a byte here, losing its high digits.)
    case 0: line->Envelope = static_cast<uint16_t>((line->Envelope & 0x0FFF) | (index << 12)); break;
    case 1: line->Envelope = static_cast<uint16_t>((line->Envelope & 0xF0FF) | (index << 8)); break;
    case 2: line->Envelope = static_cast<uint16_t>((line->Envelope & 0xFF0F) | (index << 4)); break;
    case 3: line->Envelope = static_cast<uint16_t>((line->Envelope & 0xFFF0) | index); break;
    case 5: line->Noise = static_cast<uint8_t>((line->Noise & 15) | (index << 4)); break;
    case 6: line->Noise = static_cast<uint8_t>((line->Noise & 0xF0) | index); break;
    case 12:
        ch.Sample = static_cast<uint8_t>(index);
        if (index > 0 && testSample && onSampleNumber)
            onSampleNumber(index);
        break;
    case 13:
        ch.Envelope = static_cast<uint8_t>(index);
        DoAutoEnv(LineIndex());
        break;
    case 14:
        ch.Ornament = static_cast<uint8_t>(index);
        if (index > 0 && !testSample && onOrnamentNumber)
            onOrnamentNumber(index);
        break;
    case 15: ch.Volume = static_cast<int8_t>(index); break;
    case 17: ch.AdditionalCommand.Number = static_cast<uint8_t>(index); break;
    case 18: ch.AdditionalCommand.Delay = static_cast<uint8_t>(index); break;
    case 19:
        ch.AdditionalCommand.Parameter = static_cast<uint8_t>((ch.AdditionalCommand.Parameter & 15) | (index << 4));
        break;
    case 20:
        ch.AdditionalCommand.Parameter = static_cast<uint8_t>((ch.AdditionalCommand.Parameter & 0xF0) | index);
        break;
    default: break;
    }

    r.redraw = true;
    r.modified = false;
    r.playTestLine = LineIndex();
    return r;
}

SamOrnRequests TestLine::openSample()
{
    SamOrnRequests r;
    if (!vtm)
        return r;
    const int sample = vtm->ReservedPattern.Lines[static_cast<size_t>(LineIndex())].Channel[0].Sample;
    if (!testSample)
        vtm->ReservedPattern.Lines[1] = vtm->ReservedPattern.Lines[0];
    r.openSample = sample;
    r.redraw = true;
    return r;
}

SamOrnRequests TestLine::openOrnament()
{
    SamOrnRequests r;
    if (!vtm)
        return r;
    const int ornament = vtm->ReservedPattern.Lines[static_cast<size_t>(LineIndex())].Channel[0].Ornament;
    if (testSample)
        vtm->ReservedPattern.Lines[0] = vtm->ReservedPattern.Lines[1];
    r.openOrnament = ornament;
    r.redraw = true;
    return r;
}

SamOrnRequests TestLine::KeyDown(const KeyEvent& e)
{
    SamOrnRequests r;
    forwardToEditor = false;
    vt::Line* line = Line();
    if (!line)
        return r;
    vt::ChannelLine& ch = line->Channel[0];
    const bool none = !e.mods.shift && !e.mods.control && !e.mods.alt;
    const char c = KeyChar(e);

    // Alt+1..8: the octave
    if (e.mods.alt && c >= '1' && c <= '8') {
        if (IsKeyPressed(e))
            return r;
        SetKeyPressed(e);
        testOct = c - '0';
        const int note = (ch.Note % 12) + (testOct - 1) * 12;
        if (testSample && onBaseNoteChanged)
            onBaseNoteChanged(note);
        ch.Note = static_cast<int8_t>(note);
        r.redraw = true;
        r.Merge(PlayCurrentNote());
        return r;
    }

    if (none) {
        switch (e.key) {
        case Key::Up:
            if (cursorX == 8) {
                int note = ch.Note;
                if (note < 96 - 12) {
                    note += 12;
                    testOct++;
                }
                if (testSample && onBaseNoteChanged)
                    onBaseNoteChanged(note);
                ch.Note = static_cast<int8_t>(note);
                DoAutoEnv(LineIndex());
            } else if (cursorX == 12) {
                if (ch.Sample + 1 <= 31) {
                    if (testSample && onSampleNumber)
                        onSampleNumber(ch.Sample + 1);
                    else
                        ch.Sample++;
                }
            } else if (cursorX == 13) {
                if (ch.Envelope + 1 <= 15)
                    ch.Envelope++;
            } else if (cursorX == 14) {
                if (ch.Ornament + 1 <= 15)
                    ch.Ornament++;
            } else if (cursorX == 15) {
                if (ch.Volume + 1 <= 15)
                    ch.Volume++;
            } else if (cursorX == 5 || cursorX == 6) {
                if (line->Noise + 1 <= 31)
                    line->Noise++;
            } else if (cursorX >= 0 && cursorX <= 4) {
                if (line->Envelope + 1 <= 0xFFFF)
                    line->Envelope++;
            }
            r.redraw = true;
            return r;
        case Key::Down:
            if (cursorX == 8) {
                int note = ch.Note;
                if (note >= 12) {
                    note -= 12;
                    testOct--;
                }
                if (testOct == 0)
                    testOct = 1;
                if (testSample && onBaseNoteChanged)
                    onBaseNoteChanged(note);
                ch.Note = static_cast<int8_t>(note);
                DoAutoEnv(LineIndex());
            } else if (cursorX == 12) {
                if (ch.Sample - 1 > 0) {
                    if (testSample && onSampleNumber)
                        onSampleNumber(ch.Sample - 1);
                    else
                        ch.Sample--;
                }
            } else if (cursorX == 13) {
                if (ch.Envelope > 0)
                    ch.Envelope--;
            } else if (cursorX == 14) {
                if (ch.Ornament > 0)
                    ch.Ornament--;
            } else if (cursorX == 15) {
                if (ch.Volume - 1 > 0)
                    ch.Volume--;
            } else if (cursorX == 5 || cursorX == 6) {
                if (line->Noise > 0)
                    line->Noise--;
            } else if (cursorX >= 0 && cursorX <= 4) {
                if (line->Envelope > 0)
                    line->Envelope--;
            }
            r.redraw = true;
            return r;
        case Key::Left:
            if (cursorX > 0) {
                if (cursorX == 12)
                    cursorX -= 4;
                else if (ColSpace(cursorX - 1))
                    cursorX -= 2;
                else
                    cursorX--;
                r.redraw = true;
            }
            return r;
        case Key::Right:
            if (cursorX < 20) {
                cursorX++;
                if (ColSpace(cursorX))
                    cursorX++;
                else if (cursorX == 9)
                    cursorX += 3;
                r.redraw = true;
            }
            return r;
        default:
            break;
        }
        if (c == '`') {
            r.focusEditor = true;
            return r;
        }
        if (!IsKeyPressed(e) && e.key == Key::Character) {
            if (cursorX == 8)
                return doNoteKey(e);
            return doOtherKeys(e);
        }
        return r;
    }

    if (e.mods.control && !(e.mods.shift && editor::NoteKey(e) >= -1)) {
        switch (e.key) {
        case Key::Right:
            if (cursorX < 17) {
                cursorX = ColTabs[ColTab(cursorX) + 1];
                r.redraw = true;
            }
            break;
        case Key::Left:
            if (cursorX > 4) {
                cursorX = ColTabs[ColTab(cursorX) - 1];
                r.redraw = true;
            }
            break;
        case Key::NumpadPlus:
        case Key::NumpadMinus:
            forwardToEditor = true;
            break;
        case Key::Return:
            if (cursorX == 12)
                return openSample();
            if (cursorX == 14)
                return openOrnament();
            break;
        default:
            break;
        }
        return r;
    }

    if (e.mods.shift) {
        if (!IsKeyPressed(e) && cursorX == 8)
            return doNoteKey(e);
    }
    return r;
}

SamOrnRequests TestLine::KeyUp(const KeyEvent& e)
{
    SamOrnRequests r;
    if (IsKeyPressed(e)) {
        r.stopTestLine = true;
        keyPressed_.clear();
    }
    return r;
}

SamOrnRequests TestLine::Click(int col, const Modifiers& mods)
{
    if (col == 12 && mods.control)
        return openSample();
    if (col == 14 && mods.control)
        return openOrnament();

    SamOrnRequests r;
    if (col >= 9 && col <= 10)
        col = 8;
    if (col >= 0 && col <= 20 && !ColSpace(col))
        cursorX = col;
    r.redraw = true;
    return r;
}

void TestLine::FillFromPattern(vt::VTM& vtm, const vt::Pattern& pattern, int lineIndex, int channel, int& sampleOut,
                               int& ornamentOut)
{
    const auto at = [&](int i) -> const vt::ChannelLine& {
        return pattern.Lines[static_cast<size_t>(i)].Channel[static_cast<size_t>(channel)];
    };
    const vt::ChannelLine& cl = at(lineIndex);
    int note = cl.Note;
    const int cursorNote = cl.Note;
    int sample = cl.Sample;
    int ornament = cl.Ornament;
    int volume = cl.Volume;
    int envelope = cl.Envelope;
    int number = cl.AdditionalCommand.Number;
    int delay = cl.AdditionalCommand.Delay;
    int parameter = cl.AdditionalCommand.Parameter;
    int lineEnvelope = pattern.Lines[static_cast<size_t>(lineIndex)].Envelope;
    const int lineNoise = pattern.Lines[static_cast<size_t>(lineIndex)].Noise;

    if (note == -1)
        for (int i = lineIndex - 1; i >= 0; i--)
            if (at(i).Note != -1) {
                note = at(i).Note;
                break;
            }
    if (sample == 0)
        for (int i = lineIndex - 1; i >= 0; i--)
            if (at(i).Sample != 0) {
                sample = at(i).Sample;
                break;
            }
    if (ornament == 0)
        for (int i = lineIndex - 1; i >= 0; i--)
            if (at(i).Ornament != 0) {
                ornament = at(i).Ornament;
                break;
            }
    if (envelope == 0)
        for (int i = lineIndex - 1; i >= 0; i--)
            if (at(i).Envelope != 0) {
                envelope = at(i).Envelope;
                break;
            }
    if (volume == 0)
        for (int i = lineIndex - 1; i >= 0; i--)
            if (at(i).Volume != 0) {
                volume = at(i).Volume;
                break;
            }
    if (cursorNote == -1) {
        int prev = -1;
        for (int i = lineIndex - 1; i >= 0; i--)
            if (at(i).Note != -1) {
                prev = i;
                break;
            }
        if (prev >= 0) {
            if (number == 0)
                number = at(prev).AdditionalCommand.Number;
            if (delay == 0)
                delay = at(prev).AdditionalCommand.Delay;
            if (parameter == 0)
                parameter = at(prev).AdditionalCommand.Parameter;
        }
    }
    if (lineEnvelope == 0)
        for (int i = lineIndex - 1; i >= 0; i--)
            if (pattern.Lines[static_cast<size_t>(i)].Envelope != 0) {
                // (C# cast this to a byte)
                lineEnvelope = pattern.Lines[static_cast<size_t>(i)].Envelope;
                break;
            }

    vt::Line& t = vtm.ReservedPattern.Lines[0];
    vt::ChannelLine& c = t.Channel[0];
    c.Note = static_cast<int8_t>(note);
    c.Sample = static_cast<uint8_t>(sample);
    c.Ornament = static_cast<uint8_t>(ornament);
    c.Volume = static_cast<int8_t>(volume);
    c.Envelope = static_cast<uint8_t>(envelope);
    c.AdditionalCommand.Number = static_cast<uint8_t>(number);
    c.AdditionalCommand.Delay = static_cast<uint8_t>(delay);
    c.AdditionalCommand.Parameter = static_cast<uint8_t>(parameter);
    t.Envelope = static_cast<uint16_t>(lineEnvelope);
    t.Noise = static_cast<uint8_t>(lineNoise);
    sampleOut = sample;
    ornamentOut = ornament;
}

} // namespace editor
