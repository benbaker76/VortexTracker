// libvt: what the C# tracker's windows did for the player during a WAV
// export (ChildForm.SetFromAndToPosition, RestartPlayingPosition,
// RerollToInt, ChangePositions), for hosts without those windows: vtcli,
// which checks the export against the C# output, and the app's own Export
// WAV. Not part of the C# LibVT.
#pragma once

#include <array>

namespace vt {

class AppEventArgs;

class Headless {
public:
    // Before WaveAyumi::CreateWaveAyumi: forget the previous export's
    // window positions.
    static void BeginExport();
    // Answers SetFromAndToPosition (the whole module if WaveAyumi::PlayAll,
    // else the caller's WaveAyumi::FromPosition..ToPosition),
    // RestartPlayingPosition and
    // ChangePositions (and completes the event). false for any other event,
    // which the caller handles.
    static bool Dispatch(AppEventArgs& e);

    static void RestartPlayingPosition(int position);
    static void RerollToInt(int intIndex, int chip);
    static void ChangePositions(int chip);

private:
    // ChildForm's per-window position index (chip 0 is the lead window)
    inline static std::array<int, 3> WindowPositionIndex{};
};

} // namespace vt
