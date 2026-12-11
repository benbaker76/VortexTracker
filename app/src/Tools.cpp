#include "Tools.h"

#include "editor/PatternEditor.h"

#include <vt/Constants.h>
#include <vt/Helpers.h>
#include <vt/Pattern.h>
#include <vt/VTM.h>
#include <vt/VTModule.h>
#include <vt/WaveOutAPI.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace tools {

bool TracksOp(editor::PatternEditor& editor, int fPat, int fLin, int fChn, int tPat, int tLin, int tChn, TrackOp op,
              const TrackArea& area)
{
    vt::VTM* m = editor.Module();
    if (!m || fPat < 0 || tPat < 0 || fPat > vt::MaxPatternIndex || tPat > vt::MaxPatternIndex)
        return false;
    fChn = std::clamp(fChn, 0, 2);
    tChn = std::clamp(tChn, 0, 2);
    auto lock = vt::WaveOutAPI::LockAudio();
    if (!m->Patterns[static_cast<size_t>(fPat)] && !m->Patterns[static_cast<size_t>(tPat)])
        return false;
    vt::VTModule::ValidatePattern(fPat, *m);
    vt::VTModule::ValidatePattern(tPat, *m);
    if (op == TrackOp::Copy) {
        // the pattern before the copy, for undo. (TransposePattern: the same
        // swap-the-pattern record as TracksManagerCopy, and AddPatternUndo
        // keeps the pattern number only for it.)
        editor.AddPatternUndo(editor::ChangeAction::TransposePattern, tPat);
    } else {
        editor.DisposeUndo(editor.Chip());
    }
    vt::Pattern& from = *m->Patterns[static_cast<size_t>(fPat)];
    vt::Pattern& to = *m->Patterns[static_cast<size_t>(tPat)];
    for (int i = 0; i < area.lines; i++) {
        // all the pattern's lines, even past its length (as the C#)
        if (i + fLin >= vt::MaxPatternLength || i + tLin >= vt::MaxPatternLength)
            break;
        auto& fl = from.Lines[static_cast<size_t>(i + fLin)];
        auto& tl = to.Lines[static_cast<size_t>(i + tLin)];
        if (area.envelope) {
            const auto j = fl.Envelope;
            switch (op) {
            case TrackOp::Copy: tl.Envelope = j; break;
            case TrackOp::Move: tl.Envelope = j; fl.Envelope = 0; break;
            case TrackOp::Swap: fl.Envelope = tl.Envelope; tl.Envelope = j; break;
            }
        }
        if (area.noise) {
            const auto j = fl.Noise;
            switch (op) {
            case TrackOp::Copy: tl.Noise = j; break;
            case TrackOp::Move: tl.Noise = j; fl.Noise = 0; break;
            case TrackOp::Swap: fl.Noise = tl.Noise; tl.Noise = j; break;
            }
        }
        const vt::ChannelLine line = fl.Channel[static_cast<size_t>(fChn)];
        switch (op) {
        case TrackOp::Copy: tl.Channel[static_cast<size_t>(tChn)] = line; break;
        case TrackOp::Move: {
            tl.Channel[static_cast<size_t>(tChn)] = line;
            vt::ChannelLine& c = fl.Channel[static_cast<size_t>(fChn)];
            c.Note = -1;
            c.Sample = 0;
            c.Ornament = 0;
            c.Volume = 0;
            c.Envelope = 0;
            c.AdditionalCommand.Number = 0;
            c.AdditionalCommand.Delay = 0;
            c.AdditionalCommand.Parameter = 0;
            break;
        }
        case TrackOp::Swap:
            fl.Channel[static_cast<size_t>(fChn)] = tl.Channel[static_cast<size_t>(tChn)];
            tl.Channel[static_cast<size_t>(tChn)] = line;
            break;
        }
    }
    return true;
}

bool TransposeColumns(editor::PatternEditor& editor, int pattern, bool envelope, const std::array<bool, 3>& channels,
                      int fromLine, int toLine, int semitones, bool makeUndo)
{
    vt::VTM* m = editor.Module();
    if (!m || semitones == 0 || pattern < 0 || pattern > vt::MaxPatternIndex)
        return false;
    auto lock = vt::WaveOutAPI::LockAudio();
    vt::Pattern* p = m->Patterns[static_cast<size_t>(pattern)].get();
    if (!p)
        return false;
    if (!envelope && !channels[0] && !channels[1] && !channels[2])
        return false;
    toLine = std::min(toLine, vt::MaxPatternLength - 1);
    fromLine = std::max(0, fromLine);
    if (fromLine > toLine)
        return false;
    if (makeUndo)
        editor.AddPatternUndo(editor::ChangeAction::TransposePattern, pattern);
    for (size_t c = 0; c < 3; c++) {
        if (!channels[c])
            continue;
        for (int i = fromLine; i <= toLine; i++) {
            vt::ChannelLine& cl = p->Lines[static_cast<size_t>(i)].Channel[c];
            if (cl.Note >= 0) {
                const int j = cl.Note + semitones;
                if (j >= 0 && j < 96)
                    cl.Note = static_cast<int8_t>(j);
            }
        }
    }
    if (envelope) {
        // (C#: Math.Exp(-semiTones / 12 * ...) divides as integers)
        const double scale = std::exp(static_cast<double>(-semitones / 12) * std::log(2.0));
        for (int i = fromLine; i <= toLine; i++) {
            const int old = p->Lines[static_cast<size_t>(i)].Envelope;
            if (old == 0)
                continue;
            const int note = vt::VTModule::GetNoteByEnvelope2(m->NoteTable, old);
            int scaled;
            if (note > 0) {
                if (note + semitones < 0 || note + semitones >= 96)
                    continue;
                scaled = static_cast<int>(
                    vt::RoundHalfEven(vt::VTModule::GetNoteFreq(m->NoteTable, note + semitones) / 16.0));
            } else
                scaled = static_cast<int>(vt::RoundHalfEven(old * scale));
            if (scaled >= 0 && scaled < 0x10000)
                p->Lines[static_cast<size_t>(i)].Envelope = static_cast<uint16_t>(scaled);
        }
    }
    return true;
}

void TransposeModule(editor::PatternEditor& editor, bool envelope, const std::array<bool, 3>& channels, int semitones)
{
    if (!editor.Module())
        return;
    editor.DisposeUndo(editor.Chip());
    // (C#: i < VTModule.MaxPatternIndex, so the last pattern is left as it is)
    for (int i = 0; i < vt::MaxPatternIndex; i++)
        TransposeColumns(editor, i, envelope, channels, 0, vt::MaxPatternLength - 1, semitones, false);
}

std::array<bool, 32> UsedSamples(const vt::VTM& vtm)
{
    std::array<bool, 32> used{};
    for (int pos = 0; pos < vtm.Positions.Length; pos++) {
        const int pat = vtm.Positions.Value[static_cast<size_t>(pos)];
        if (pat < 0 || pat > vt::MaxPatternIndex)
            continue;
        const vt::Pattern* p = vtm.Patterns[static_cast<size_t>(pat)].get();
        if (!p)
            continue;
        for (int line = 0; line < p->Length; line++)
            for (const vt::ChannelLine& c : p->Lines[static_cast<size_t>(line)].Channel)
                if (c.Sample > 0 && c.Sample < 32)
                    used[c.Sample] = true;
    }
    return used;
}

} // namespace tools
