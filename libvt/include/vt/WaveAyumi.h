// libvt: WAV export with the Ayumi engine (port of LibVT/WaveAyumi.cs).
//
// CreateWaveAyumi renders AY::PlayingModule[0..ChipCount-1] to a WAV file,
// synchronously, on the caller's thread. Like the C# version it asks the UI
// (AppEvents::SendEvent) to set the export range (SetFromAndToPosition) and
// to move to the next position at the end of each pattern (ChangePositions,
// with the chip index): without a handler for ChangePositions the export
// never ends. For a headless export, route those two events to
// HeadlessSetFromAndToPosition / HeadlessChangePositions below, which do what
// the C# UI's handlers did. ProgressBar events became the Progress callback.
#pragma once

#include "vt/Ayumi.h"
#include "vt/Constants.h"

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace vt {

enum class ProgressType {
    Initialize,
    Update,
    Complete
};

class ProgressBarEventArgs {
public:
    ProgressType Type = ProgressType::Complete;
    std::string Text;
    int Minimum = 0;
    int Maximum = 0;
    int Step = 0;
    int Value = 0;

    ProgressBarEventArgs(std::string text, int minimum, int maximum, int step, int value)
        : Type(ProgressType::Initialize), Text(std::move(text)), Minimum(minimum), Maximum(maximum), Step(step),
          Value(value)
    {
    }

    explicit ProgressBarEventArgs(int value) : Type(ProgressType::Update), Value(value) {}

    ProgressBarEventArgs() : Type(ProgressType::Complete) {}
};

class WaveAyumi {
public:
    static constexpr int AudioBufferSize = 4096;

    inline static int SampleRate = 44100;
    inline static int BitRate = 16;     // 8 (unsigned), 16, 24, 32
    inline static int NumChannels = 2;
    inline static bool IsYm = true;
    // Interrupts per output sample: (IntFreq / 1000.0) / SampleRate. The
    // caller sets it (the C# UI did, from the module's IntFreq).
    inline static double IsrStep = 0;
    inline static int FromPosition = 0;
    inline static int ToPosition = 0;
    inline static int PositionCount = 0;
    inline static bool PlayAll = false;
    inline static bool ExportSelected = false; // becomes PlayAll (sic, as in C#)
    inline static bool ExportSeparate = false;
    inline static std::array<int, 3> PrevPosNum{};
    inline static std::array<int, 3> PrevPatNum{};
    inline static bool Separate = false;

    // Replaces AppEvents ProgressBar: Initialize (text, range), Update
    // (value: positions done), Complete. Called on the exporting thread.
    inline static std::function<void(const ProgressBarEventArgs&)> Progress;

    // Returns "" (C# returned null in every case). Writes `fileName` (and
    // uses `fileName` + ".tmp" meanwhile).
    static std::string CreateWaveAyumi(const std::filesystem::path& fileName);

    static void SetAyumiParams(Ayumi* ayumi, int chipIndex);
    static void FillBuffer(std::array<std::unique_ptr<Ayumi>, 3>& ayumi);
    static void SwapMixer();
    static void SoloMixer(int ch);

    // Not in C#: what the C# UI did for the export's events, with the lead
    // window being chip 0 and no position selection, for headless use.
    // SetFromAndToPosition: if PlayAll, the whole module (0 .. Length - 1);
    // otherwise FromPosition / ToPosition as the caller set them.
    static void HeadlessSetFromAndToPosition();
    // ChangePositions(chip), called with VTModule pointing at that chip.
    static void HeadlessChangePositions(int chip);

private:
    inline static int PrevChanAlloc = 0;
    inline static double IsrCounter = 0;
    inline static int RealBufferSize = 0;
    inline static int CurPosition = 0;
    inline static bool PrevLoopAllowed = false;
    inline static bool IsPlaying_Old = false;
    inline static bool HasReset_Old = false;
    inline static std::string CurName, Names;
    inline static int CurChan = 0;
    inline static std::array<bool, MaxSoundChipCount * 3 * 3> StoredMix{};
    inline static std::vector<uint8_t> AudioBuffer;
    inline static int BytesPerSample = 0;
    inline static int FrameBytes = 0;
    inline static int TotalBytes = 0;
};

} // namespace vt
