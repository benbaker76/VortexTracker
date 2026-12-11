// The pattern operations behind the Tracks Manager, Global Transposition and
// Toggle Samples dialogs, ported from the C# TracksManagerForm.TracksOp,
// MainForm.TransposeColumns, GlobalTransForm.TransposeButton_Click and
// ToggleSamplesForm.CheckUsedSamples. They work on the pattern editor's
// current chip (the C#'s active window) and record undo where the C# did.
#pragma once

#include <array>

namespace vt {
class VTM;
}
namespace editor {
class PatternEditor;
}

namespace tools {

// TracksManagerForm.TracksOp: `lines` lines of channel fChn from pattern
// fPat line fLin to tChn of tPat at tLin (with the envelope and noise
// columns if asked). op 0 copies (with undo), 1 moves (the source is
// cleared), 2 swaps. Move and swap can't be undone: the caller asks first,
// as the C# did, and the undo list is cleared here. false if neither
// pattern exists (nothing done).
enum class TrackOp { Copy = 0, Move = 1, Swap = 2 };
struct TrackArea {
    int lines = 64;
    bool envelope = false;
    bool noise = false;
};
bool TracksOp(editor::PatternEditor& editor, int fPat, int fLin, int fChn, int tPat, int tLin, int tChn, TrackOp op,
              const TrackArea& area);

// MainForm.TransposeColumns: notes of the channels in `channels` (and the
// envelope column) of lines fromLine..toLine of `pattern`, by `semitones`.
// With makeUndo the pattern before goes on the undo list. false if nothing
// was to be done (no pattern, no column, 0 semitones).
bool TransposeColumns(editor::PatternEditor& editor, int pattern, bool envelope, const std::array<bool, 3>& channels,
                      int fromLine, int toLine, int semitones, bool makeUndo);

// GlobalTransForm "Whole Module": every pattern, no undo (the caller asks
// first; the undo list is cleared here).
void TransposeModule(editor::PatternEditor& editor, bool envelope, const std::array<bool, 3>& channels, int semitones);

// ToggleSamplesForm.CheckUsedSamples: the samples the position list uses
// (index = sample number, 1..31).
std::array<bool, 32> UsedSamples(const vt::VTM& vtm);

} // namespace tools
