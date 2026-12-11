// libvt: playback control and the pull renderer (port of LibVT/WaveOutAPI.cs).
//
// The C# class opened an OpenAL device, ran a "WO" thread that refilled
// BufferCount OpenAL buffers of BufferLength frames with AY::MakeBuffer, and
// a command thread that applied play/stop/reset requests. libvt has no audio
// device and no thread: the application's audio callback (SDL3) calls
//
//     WaveOutAPI::Render(dst, bytes);
//
// which hands out the stream that the C# WO thread produced, block after
// block: whenever its internal buffer (one C# OpenAL buffer, BufferLength
// frames) is used up it runs AY::MakeBuffer for the next one, so the sample
// stream does not depend on how the caller slices it.
//
// THREADING
// * All the player state (AY, SoundChip, Ayumi, VTModule play state,
//   PlayGrid) is guarded by one recursive mutex, the "audio mutex". Render
//   holds it while it copies out and renders; the play/stop/reset commands
//   take it and apply their change at once (in C# they were queued to the
//   command thread and applied there). So a command is never applied in the
//   middle of a buffer, as in C#.
// * The UI must hold LockAudio() when it reads or changes player state
//   directly while playing (VTModule play state, PlayGrid, the spectrum/VU
//   levels of AY::SoundChip, editing the playing module...).
// * Render never waits for the UI: what it tells the UI goes through
//   AppEvents::PostEvent. PlaybackEnded and AY::RegisterEvent are called on
//   the audio thread (see each).
//
// FORMAT: interleaved little-endian PCM, SampleRate Hz, NumberOfChannels
// (1/2) channels of SampleBit bits: 8 = unsigned, 16/24/32 = signed (24 is
// packed 3 bytes). Engine 2 (Ayumi, the default) never uses 8 bits; SDL3 has
// no packed 24-bit format, so use 16 or 32 for the device.
#pragma once

#include "vt/Constants.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace vt {

class VTM;

class PlayInfo {
public:
    int Position = 0;
    int Pattern = 0;
    int Line = 0;

    std::string ToString() const;
};

class PlayGrid {
public:
    std::array<PlayInfo, 3> Module{};
};

class EMultiMediaError : public std::runtime_error {
public:
    explicit EMultiMediaError(const std::string& message) : std::runtime_error(message) {}
};

class WaveOutAPI {
public:
    static constexpr int WAVE_MAPPER = -1;

    inline static int BufferCount = 3;
    inline static int BufferLength = 0;      // frames per block (one C# OpenAL buffer)
    inline static int BufferPosition = 0;    // frames written into the block being rendered
    inline static int BufferLengthMs = 100;
    inline static uint32_t TickCount = 0;    // frames rendered since InitForAllTypes / ResetPlaying
    inline static std::atomic<bool> IsPlaying{false};
    inline static std::atomic<bool> HasReset{false};
    inline static int InterruptFreq = 48828;
    inline static int NumberOfChannels = 2;
    inline static int SampleRate = 44100;
    inline static int SampleBit = 16;
    // Entry TickCount % PlayGridLength holds every chip's position, pattern
    // and line at the time that frame was rendered. PlayGridLength is
    // BufferLength * BufferCount * 2 frames, so a frame's entry stays valid
    // for that long after it was rendered.
    inline static std::vector<vt::PlayGrid> PlayGrid;
    inline static uint32_t PlayGridLength = 0;
    inline static uint32_t PlayGridIndex = 0;
    inline static bool LineReady = false;
    inline static std::atomic<bool> ExportStarted{false};
    inline static std::atomic<bool> ExportFinished{false};
    inline static int ExportLoops = 0;
    // Not in C#: set while WaveAyumi::CreateWaveAyumi runs on the player
    // state. Render then writes silence and leaves the player alone (C# had
    // no WO thread running during an export; here the app's audio callback
    // keeps calling Render).
    inline static std::atomic<bool> Exporting{false};
    inline static std::atomic<bool> AudioProblem{false};
    // Called once when playback ends: from Render (the audio thread) when
    // the song ended by itself (after AppEvents::PostEvent(FinalizeWO), as
    // in C#), or from StopPlaying's caller when it was stopped. The audio
    // mutex is not held. Do not block in it; post to the UI.
    inline static std::function<void()> PlaybackEnded;
    // Called (with the audio lock held) after a play command has reset the
    // AY settings with AY::SetDefault, so the host can apply its own (chip
    // type, channel allocation, panning). Not in C#, where the play command
    // silently discarded them.
    inline static std::function<void()> PlayContextApplied;
    static constexpr int BufferCountDefault = 3;
    static constexpr int BufferLengthMsDefault = 100;

    // The OpenAL device name of C#. libvt opens no device: kept only so
    // settings code has somewhere to put it; the app uses it for SDL.
    inline static std::string WODevice;

    // ---------------------------------------------------------------------
    // Pull renderer (replaces WOThreadFunc / ResetOpenALBuffers / OpenAL).

    // Writes exactly `bytes` bytes of PCM in the current format to `buffer`
    // and returns `bytes` (0 if buffer is null or bytes <= 0). Call it from
    // the audio callback; ask for whole frames (multiples of FrameBytes()).
    // When nothing plays, while playback is reset (ResetPlaying..
    // UnResetPlaying), and after the end, it writes silence (0x80 for 8-bit,
    // else 0). Takes the audio mutex for the whole call.
    static int Render(uint8_t* buffer, int bytes);

    // Bytes per frame in the current format: SampleBit / 8 * NumberOfChannels.
    static int FrameBytes();

    // The audio mutex (recursive). Hold it to read or change player state
    // from another thread while playing.
    [[nodiscard]] static std::unique_lock<std::recursive_mutex> LockAudio();

    // Frames handed out by Render since Initialize() (or the first Render),
    // silence included: the position, in frames, of the end of the stream
    // the app has been given. Monotonic.
    static uint64_t TotalSamplesRendered();

    // As C#'s TotalSamplesPlayed: frames handed out since playback (re)started
    // (StartWOThread / UnResetPlaying). C# added the OpenAL source offset and
    // took it modulo PlayGridLength to index PlayGrid; prefer GetPlayPosition.
    static int TotalSamplesPlayed();

    // Cursor sync: the play grid entry (every chip's position, pattern, line)
    // of the frame at `streamFrame` on the TotalSamplesRendered() timeline.
    // For the frame being heard now, pass
    //     TotalSamplesRendered() - (frames queued in the device, not yet heard)
    // (with SDL3: SDL_GetAudioStreamQueued(stream) / FrameBytes(), plus the
    // device's own latency if you want to be exact). Returns false when that
    // frame was not rendered by the player (silence, before start, after the
    // end), or its entry has been overwritten or invalidated since (playback
    // restarted, grid resized) – keep the previous cursor then.
    static bool GetPlayPosition(uint64_t streamFrame, std::array<PlayInfo, 3>& result);

    // Same, given how many bytes the device still has queued.
    static bool GetAudiblePlayPosition(uint64_t queuedBytes, std::array<PlayInfo, 3>& result);

    // ---------------------------------------------------------------------
    // The C# API.

    static void SkipRedraw();
    static void WaitForWOThreadExit(); // no thread: nothing to wait for
    static void StopPlaying();
    static bool AllBuffersDone();      // the internal block has been handed out
    static void ClearBuffers();
    static void StartWOThread();

    static void EnqueuePlayModule(VTM* vtm, VTM* vtm2, VTM* vtm3, int chipCount, bool loopEnabled);
    static void EnqueuePlayPattern(VTM* vtm, VTM* vtm2, VTM* vtm3, int chipCount, bool loopEnabled, int patternIndex);
    static void EnqueuePlayPatternLine(VTM* vtm, VTM* vtm2, VTM* vtm3, int chipCount, bool loopEnabled,
                                       int patternIndex, int lineIndex);
    static void EnqueuePlayLine(VTM* vtm, int patternIndex, int lineIndex);

    static void StopOpenAL(); // no device: nothing to do
    static void WOThreadFinalization();
    static void ResetAYChipEmulation(int chip);
    static void InitForAllTypes(bool all);
    static bool WOThreadActive(); // true while playing
    static void ResetPlaying();
    static void UnResetPlaying();

    // Writes the canonical 44-byte PCM WAV header. Throws
    // std::invalid_argument on bad parameters (C#: ArgumentException).
    static void WriteWaveHeader(std::ostream& stream, int dataLength, int sampleRate, int16_t bitsPerSample,
                                int16_t channels);

    // ConvertTrackerModule and LoadTrackerModule (from ChildForm.cs in C#)
    // are in vt/ModuleLoader.h (class ModuleLoader).

    static void Initialize();
    static void Shutdown();

    // Internal: AY::InitPlayGrid tells the position lookup that old grid
    // entries are gone.
    static void PlayGridChanged();

private:
    enum class AudioCommandType {
        Start,
        Stop,
        Reset,
        Unreset,
        PlayModule,
        PlayPattern,
        PlayPatternLine,
        PlayLine
    };

    struct AudioCommand {
        AudioCommandType Type = AudioCommandType::Start;
        VTM* Vtm = nullptr;
        VTM* Vtm2 = nullptr;
        VTM* Vtm3 = nullptr;
        int ChipCount = 0;
        bool LoopEnabled = false;
        int PatternIndex = 0;
        int LineIndex = 0;
    };

    // One rendered block: which stream frames carry which TickCount values.
    // (No member initializers: GCC rejects them in a nested class used by a
    // static member initializer of the enclosing class. Value-initialize.)
    struct BlockRecord {
        uint64_t StreamFrame; // first frame on the TotalSamplesRendered() timeline
        uint32_t Tick;        // TickCount of that frame
        uint32_t Frames;      // frames rendered by the player (the rest is padding)
        uint32_t Generation;  // _gridGeneration when rendered
    };

    static void EnqueueCommand(AudioCommandType commandType);
    static void EnqueueCommand(const AudioCommand& command);
    static bool ExecuteCommand(const AudioCommand& command);
    static void ApplyPlayContext(const AudioCommand& command);
    static void StartWOThreadInternal();
    static bool StopPlayingInternal();
    static void ResetPlayingInternal();
    static void UnResetPlayingInternal();
    static void ResetStreamBuffers();
    static void RenderNextBlock();

    inline static std::recursive_mutex _audioMutex;
    inline static std::vector<uint8_t> _block;  // the current block (one C# OpenAL buffer)
    inline static size_t _blockFill = 0;        // valid bytes in _block
    inline static size_t _blockRead = 0;        // bytes of it handed out
    inline static uint64_t _streamBytes = 0;    // bytes handed out by Render, ever
    inline static uint64_t _restartBytes = 0;   // _streamBytes when playback (re)started
    inline static bool _ended = false;          // natural end reached, PlaybackEnded called
    inline static uint32_t _gridGeneration = 0; // bumped when TickCount restarts or the grid is rebuilt
    inline static std::array<BlockRecord, 64> _blocks{};
    inline static size_t _blockCount = 0;       // records written, ever (ring index = count % size)
};

} // namespace vt
