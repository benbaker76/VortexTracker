// libvt: port of LibVT/WaveOutAPI.cs, with the OpenAL device and the WO /
// command threads replaced by a pull renderer (see vt/WaveOutAPI.h).
#include "vt/WaveOutAPI.h"

#include "vt/AY.h"
#include "vt/AppEvents.h"
#include "vt/Main.h"
#include "vt/PerformanceMonitor.h"
#include "vt/VTM.h"
#include "vt/VTModule.h"

#include <algorithm>
#include <cstring>
#include <ostream>
#include <stdexcept>

namespace vt {

std::string PlayInfo::ToString() const
{
    return "Position: " + std::to_string(Position) + " Pattern: " + std::to_string(Pattern) +
           " Line: " + std::to_string(Line);
}

// --------------------------------------------------------------------------
// Commands. C# queued them to a command thread (or ran them at once when
// already on it); here they run at once under the audio mutex, so they land
// between two rendered blocks as before.

void WaveOutAPI::EnqueueCommand(AudioCommandType commandType)
{
    AudioCommand command;
    command.Type = commandType;
    EnqueueCommand(command);
}

void WaveOutAPI::EnqueueCommand(const AudioCommand& command)
{
    bool ended;
    {
        auto lock = LockAudio();
        ended = ExecuteCommand(command);
    }

    // The C# WO thread's `finally` called PlaybackEnded when it exited.
    if (ended && PlaybackEnded)
        PlaybackEnded();
}

// Returns true when playback was stopped (PlaybackEnded is due).
bool WaveOutAPI::ExecuteCommand(const AudioCommand& command)
{
    switch (command.Type) {
    case AudioCommandType::Start:
        StartWOThreadInternal();
        break;
    case AudioCommandType::Stop:
        return StopPlayingInternal();
    case AudioCommandType::Reset:
        ResetPlayingInternal();
        break;
    case AudioCommandType::Unreset:
        UnResetPlayingInternal();
        break;
    case AudioCommandType::PlayModule:
        ApplyPlayContext(command);
        InitForAllTypes(true);
        StartWOThreadInternal();
        break;
    case AudioCommandType::PlayPattern:
        ApplyPlayContext(command);
        InitForAllTypes(false);
        StartWOThreadInternal();
        break;
    case AudioCommandType::PlayPatternLine:
        ApplyPlayContext(command);
        InitForAllTypes(false);
        StartWOThreadInternal();
        break;
    case AudioCommandType::PlayLine:
        ApplyPlayContext(command);
        InitForAllTypes(false);
        VTModule::Pattern_PlayCurrentLine();
        LineReady = true;
        StartWOThreadInternal();
        break;
    }

    return false;
}

void WaveOutAPI::ApplyPlayContext(const AudioCommand& command)
{
    // the output format and buffers the host set survive the reset
    // (SetDefault overwrites them before they could be read back)
    const int sampleRate = SampleRate, sampleBit = SampleBit, channels = NumberOfChannels;
    const int bufferLengthMs = BufferLengthMs, bufferCount = BufferCount;
    AY::SetDefault(AY::SampleRateDefault, AY::NumberOfChannelsDefault, AY::SampleBitDefault);
    AY::SetSampleRate(sampleRate);
    AY::SetBitRate(sampleBit);
    AY::SetNChans(channels);
    AY::SetBuffers(bufferLengthMs, bufferCount);

    AY::ChipCount = command.ChipCount;
    AY::LoopAllowed = command.LoopEnabled;
    AY::ActiveModule = command.Vtm;
    AY::PlayingModule[0] = command.Vtm;
    AY::PlayingModule[1] = command.Vtm2;
    AY::PlayingModule[2] = command.Vtm3;

    switch (command.Type) {
    case AudioCommandType::PlayModule:
        AY::PlayMode = PlayModes::PlayModule;
        for (int i = 0; i < AY::ChipCount; i++) {
            if (!AY::PlayingModule[i])
                continue;
            VTModule::Module_SetPointer(AY::PlayingModule[i], i);
            VTModule::Module_SetDelay(static_cast<int8_t>(AY::PlayingModule[i]->InitialDelay));
            VTModule::Module_SetCurrentPosition(0);
        }
        break;
    case AudioCommandType::PlayPattern:
        AY::PlayMode = PlayModes::PlayPattern;
        for (int i = 0; i < AY::ChipCount; i++) {
            if (!AY::PlayingModule[i])
                continue;
            VTModule::Module_SetPointer(AY::PlayingModule[i], i);
            VTModule::Module_SetDelay(static_cast<int8_t>(AY::PlayingModule[i]->InitialDelay));
            VTModule::Module_SetCurrentPosition(0);
            VTModule::Module_SetCurrentPattern(command.PatternIndex);
        }
        break;
    case AudioCommandType::PlayPatternLine:
        AY::PlayMode = PlayModes::PlayPattern;
        for (int i = 0; i < AY::ChipCount; i++) {
            if (!AY::PlayingModule[i])
                continue;
            VTModule::Module_SetPointer(AY::PlayingModule[i], i);
            VTModule::Module_SetDelay(static_cast<int8_t>(AY::PlayingModule[i]->InitialDelay));
            VTModule::Module_SetCurrentPattern(command.PatternIndex);
            VTModule::Pattern_SetCurrentLine(command.LineIndex);
        }
        break;
    case AudioCommandType::PlayLine:
        AY::PlayMode = PlayModes::PlayLine;
        VTModule::Module_SetPointer(AY::PlayingModule[0], 0);
        VTModule::Module_SetCurrentPattern(command.PatternIndex);
        VTModule::Pattern_SetCurrentLine(command.LineIndex);
        break;
    default:
        break;
    }

    // Not in C#: AY::SetDefault above put the chip type, panning and
    // channel allocation back to their defaults; the host puts its own back.
    if (PlayContextApplied)
        PlayContextApplied();
}

void WaveOutAPI::SkipRedraw()
{
    if (AY::PlayMode == PlayModes::PlayModule || AY::PlayMode == PlayModes::PlayPattern)
        AppEvents::ClearEvent(EventType::RedrawTracks);
}

void WaveOutAPI::WaitForWOThreadExit()
{
}

void WaveOutAPI::StopPlaying()
{
    EnqueueCommand(AudioCommandType::Stop);
}

bool WaveOutAPI::StopPlayingInternal()
{
    if (!IsPlaying)
        return false;

    IsPlaying = false;

    // C# released ResetMutex here so the WO thread could see IsPlaying =
    // false. (Its UnReset also refilled the OpenAL buffers, advancing the
    // player by BufferCount blocks that were then thrown away; that is not
    // reproduced.)
    UnResetPlayingInternal();

    // (C# joined the WO thread and tore down OpenAL here.)
    _block.clear();
    _blockFill = 0;
    _blockRead = 0;

    AY::ClearRegisters();
    AY::ClearSpec();

    // The WO thread's `finally` (not a natural end, so no FinalizeWO).
    VTModule::UnlimitedDelay = false;

    return true;
}

bool WaveOutAPI::AllBuffersDone()
{
    auto lock = LockAudio();
    return _blockRead >= _blockFill;
}

void WaveOutAPI::ClearBuffers()
{
    auto lock = LockAudio();
    std::fill(_block.begin(), _block.end(), static_cast<uint8_t>(0));
}

void WaveOutAPI::StartWOThread()
{
    EnqueueCommand(AudioCommandType::Start);
}

void WaveOutAPI::EnqueuePlayModule(VTM* vtm, VTM* vtm2, VTM* vtm3, int chipCount, bool loopEnabled)
{
    AudioCommand c;
    c.Type = AudioCommandType::PlayModule;
    c.Vtm = vtm;
    c.Vtm2 = vtm2;
    c.Vtm3 = vtm3;
    c.ChipCount = chipCount;
    c.LoopEnabled = loopEnabled;
    EnqueueCommand(c);
}

void WaveOutAPI::EnqueuePlayPattern(VTM* vtm, VTM* vtm2, VTM* vtm3, int chipCount, bool loopEnabled, int patternIndex)
{
    AudioCommand c;
    c.Type = AudioCommandType::PlayPattern;
    c.Vtm = vtm;
    c.Vtm2 = vtm2;
    c.Vtm3 = vtm3;
    c.ChipCount = chipCount;
    c.LoopEnabled = loopEnabled;
    c.PatternIndex = patternIndex;
    EnqueueCommand(c);
}

void WaveOutAPI::EnqueuePlayPatternLine(VTM* vtm, VTM* vtm2, VTM* vtm3, int chipCount, bool loopEnabled,
                                        int patternIndex, int lineIndex)
{
    AudioCommand c;
    c.Type = AudioCommandType::PlayPatternLine;
    c.Vtm = vtm;
    c.Vtm2 = vtm2;
    c.Vtm3 = vtm3;
    c.ChipCount = chipCount;
    c.LoopEnabled = loopEnabled;
    c.PatternIndex = patternIndex;
    c.LineIndex = lineIndex;
    EnqueueCommand(c);
}

void WaveOutAPI::EnqueuePlayLine(VTM* vtm, int patternIndex, int lineIndex)
{
    AudioCommand c;
    c.Type = AudioCommandType::PlayLine;
    c.Vtm = vtm;
    c.ChipCount = 1;
    c.LoopEnabled = false;
    c.PatternIndex = patternIndex;
    c.LineIndex = lineIndex;
    EnqueueCommand(c);
}

void WaveOutAPI::StartWOThreadInternal()
{
    if (WOThreadActive())
        return;

    // (C# dereferenced it regardless.)
    if (!AY::ActiveModule)
        return;

    // Configure AY frequencies
    AY::SetAYFreq(AY::ActiveModule->ChipFreq);
    AY::SetIntFreq(AY::ActiveModule->IntFreq);

    ExportStarted = false;
    AudioProblem = false;

    // How many samples per buffer (C#: before creating the OpenAL buffers;
    // note the truncating division, unlike AY::SetBuffers).
    int sampleSize = (SampleBit / 8) * NumberOfChannels;
    int samplesPerBuffer = (SampleRate * BufferLengthMs) / 1000;
    BufferLength = samplesPerBuffer;
    BufferPosition = samplesPerBuffer;

    _block.assign(static_cast<size_t>(samplesPerBuffer) * sampleSize, 0);

    // Initialize the Ayumi chips
    for (int i = 0; i < AY::ChipCount; i++) {
        AY::AyumiChip[i] = std::make_unique<Ayumi>();
        AY::AyumiChip[i]->Configure(AY::EmulatingChip == ChipType::YM, AY::AYFreq, SampleRate, AY::DCType);
        AY::AyumiChip[i]->SetDCCutoff(AY::DCCutOff);
        AY::AyumiChip[i]->SetPan(0, Main::Panoram[0] / 255.0, false);
        AY::AyumiChip[i]->SetPan(1, Main::Panoram[1] / 255.0, false);
        AY::AyumiChip[i]->SetPan(2, Main::Panoram[2] / 255.0, false);
    }

    IsPlaying = true;
    HasReset = false;

    // PlayAtUs counts from the new SongClock too (the C# never reset it: from
    // the second play on, the times ran on from the previous play's)
    AY::RestartSongClock();

    // The WO thread started with ResetOpenALBuffers.
    ResetStreamBuffers();
}

void WaveOutAPI::StopOpenAL()
{
}

void WaveOutAPI::WOThreadFinalization()
{
    auto lock = LockAudio();

    for (int i = 0; i < AY::ChipCount; i++)
        AY::AyumiChip[i] = nullptr;

    IsPlaying = false;
    HasReset = false;
    AudioProblem = false;
}

void WaveOutAPI::ResetAYChipEmulation(int chip)
{
    vt::SoundChip& soundChip = *AY::SoundChip[chip];
    soundChip.AYRegisters.Clear();
    soundChip.SetEnvelopeRegister(0);
    soundChip.FirstPeriod = false;
    soundChip.Amplitude = 0;
    soundChip.SetMixerRegister(0);
    soundChip.SetAmplitudeA(0);
    soundChip.SetAmplitudeB(0);
    soundChip.SetAmplitudeC(0);
    AY::IntFlag = false;
    AY::TikCount.SetRe(0);
    AY::CurrentTik = 0;
    soundChip.EnvelopeCounter.SetRe(0);
    soundChip.ToneCounterA.Re = 0;
    soundChip.ToneCounterB.Re = 0;
    soundChip.ToneCounterC.Re = 0;
    soundChip.NoiseCounter.Re = 0;
    soundChip.ToneA = 0;
    soundChip.ToneB = 0;
    soundChip.ToneC = 0;
    AY::ChannelL = 0;
    AY::ChannelR = 0;
    AY::TickCounter = 0;
    AY::Tik.Re = static_cast<uint32_t>(AY::DelayInTiks);
    soundChip.Noise.SetSeed(0xFFFF);
    soundChip.Noise.SetValue(0);

    soundChip.ClearSpec();

    if (AY::AyumiChip[chip])
        AY::AyumiChip[chip]->ResetChip();
}

void WaveOutAPI::InitForAllTypes(bool all)
{
    auto lock = LockAudio();

    LineReady = false;
    PlayGridIndex = 0;
    TickCount = 0;
    PlayGridChanged();

    for (int i = 0; i < AY::ChipCount; i++) {
        ResetAYChipEmulation(i);
        AY::RealEnd[i] = false;
    }

    AY::RealEndAll = false;

    if (AY::RenderEngine == 0 && AY::FilterEnabled) {
        std::fill(AY::DelayLineL.begin(), AY::DelayLineL.end(), 0);
        std::fill(AY::DelayLineR.begin(), AY::DelayLineR.end(), 0);
    }

    for (int i = AY::ChipCount - 1; i >= 0; i--) {
        if (!AY::PlayingModule[i])
            continue;

        VTModule::Module_SetPointer(AY::PlayingModule[i], i);
        VTModule::InitTrackerParameters(all);
    }
}

bool WaveOutAPI::WOThreadActive()
{
    return IsPlaying;
}

void WaveOutAPI::ResetPlaying()
{
    EnqueueCommand(AudioCommandType::Reset);
}

void WaveOutAPI::ResetPlayingInternal()
{
    if (HasReset)
        return;

    HasReset = true;
    VTModule::UnlimitedDelay = false;
    AudioProblem = false;

    // (C# took ResetMutex here, which held the WO thread off the player
    // until UnResetPlaying. Render now does nothing to the player while
    // HasReset is set; it still hands out the rest of the block already
    // rendered, as OpenAL played out the queued buffers.)

    PlayGridIndex = 0;
    TickCount = 0;
    PlayGridChanged();

    AY::ClearRegisters();
    AY::ClearSpec();
}

void WaveOutAPI::UnResetPlaying()
{
    EnqueueCommand(AudioCommandType::Unreset);
}

void WaveOutAPI::UnResetPlayingInternal()
{
    if (!HasReset)
        return;

    ResetStreamBuffers();

    AudioProblem = false;
    HasReset = false;
}

// ResetOpenALBuffers: drop what was queued and start over from the player's
// current state. C# rendered the BufferCount buffers here; Render renders
// them as they are asked for, which gives the same stream.
void WaveOutAPI::ResetStreamBuffers()
{
    _blockFill = 0;
    _blockRead = 0;
    _ended = false;
    _restartBytes = _streamBytes;
}

void WaveOutAPI::WriteWaveHeader(std::ostream& stream, int dataLength, int sampleRate, int16_t bitsPerSample,
                                 int16_t channels)
{
    if (sampleRate <= 0 || !(bitsPerSample == 8 || bitsPerSample == 16 || bitsPerSample == 24 || bitsPerSample == 32) ||
        !(channels == 1 || channels == 2))
        throw std::invalid_argument("Invalid parameters");

    int blockAlign = channels * bitsPerSample / 8;
    int bytesPerSec = sampleRate * blockAlign;
    int riffLen = dataLength + 36; // 4 ("WAVE") + 24 ("fmt ") + 8 ("data") + data

    uint8_t bytes[44] = {}; // canonical PCM header is always 44 bytes

    auto put32 = [&](int at, int32_t v) {
        for (int i = 0; i < 4; i++)
            bytes[at + i] = static_cast<uint8_t>(static_cast<uint32_t>(v) >> (8 * i));
    };
    auto put16 = [&](int at, int16_t v) {
        bytes[at] = static_cast<uint8_t>(static_cast<uint16_t>(v));
        bytes[at + 1] = static_cast<uint8_t>(static_cast<uint16_t>(v) >> 8);
    };

    std::memcpy(bytes, "RIFF", 4);
    put32(4, riffLen);
    std::memcpy(bytes + 8, "WAVE", 4);

    std::memcpy(bytes + 12, "fmt ", 4); // id
    put32(16, 16);                      // chunk size   (16 for PCM)
    put16(20, 1);                       // format tag   (1 = PCM)
    put16(22, channels);
    put32(24, sampleRate);
    put32(28, bytesPerSec);
    put16(32, static_cast<int16_t>(blockAlign));
    put16(34, bitsPerSample);

    std::memcpy(bytes + 36, "data", 4);
    put32(40, dataLength);

    stream.write(reinterpret_cast<const char*>(bytes), sizeof bytes);
}

void WaveOutAPI::Initialize()
{
    // C# created ResetMutex and the command thread here; neither exists.
}

void WaveOutAPI::Shutdown()
{
    StopPlaying();
}

// --------------------------------------------------------------------------
// Pull renderer

int WaveOutAPI::FrameBytes()
{
    return (SampleBit / 8) * NumberOfChannels;
}

std::unique_lock<std::recursive_mutex> WaveOutAPI::LockAudio()
{
    return std::unique_lock<std::recursive_mutex>(_audioMutex);
}

void WaveOutAPI::PlayGridChanged()
{
    _gridGeneration++;
}

// One pass of the C# WO loop body for one processed buffer: AY.MakeBuffer
// into it. A block cut short by the end of the song is padded with silence
// (C# queued the whole buffer with stale data from its previous use).
void WaveOutAPI::RenderNextBlock()
{
    const int frameBytes = FrameBytes();
    const size_t size = static_cast<size_t>(BufferLength) * static_cast<size_t>(frameBytes);

    if (_block.size() != size)
        _block.assign(size, 0);

    BlockRecord record{};
    record.StreamFrame = frameBytes > 0 ? _streamBytes / static_cast<uint64_t>(frameBytes) : 0;
    record.Tick = TickCount;
    record.Generation = _gridGeneration;

    AY::MakeBuffer(_block.data());

    const int frames = std::clamp(BufferPosition, 0, BufferLength);
    record.Frames = static_cast<uint32_t>(frames);
    if (record.Generation != _gridGeneration) // the grid changed under MakeBuffer
        record.Frames = 0;

    const uint8_t silence = SampleBit == 8 ? 0x80 : 0x00;
    std::fill(_block.begin() + static_cast<ptrdiff_t>(frames) * frameBytes, _block.end(), silence);

    _blocks[_blockCount % _blocks.size()] = record;
    _blockCount++;

    _blockFill = size;
    _blockRead = 0;
}

int WaveOutAPI::Render(uint8_t* buffer, int bytes)
{
    if (!buffer || bytes <= 0)
        return 0;

    bool ended = false;
    {
        auto lock = LockAudio();

        size_t done = 0;
        const size_t want = static_cast<size_t>(bytes);

        try {
            while (done < want) {
                if (_blockRead < _blockFill) {
                    const size_t n = std::min(want - done, _blockFill - _blockRead);
                    std::memcpy(buffer + done, _block.data() + _blockRead, n);
                    _blockRead += n;
                    done += n;
                    _streamBytes += n;
                    continue;
                }

                if (!IsPlaying || HasReset || _ended || Exporting)
                    break;

                // The song has ended and its last block has been handed out:
                // the C# WO loop's exit on a natural end, and its `finally`.
                if (AY::RealEndAll) {
                    _ended = true;
                    AppEvents::PostEvent(EventType::FinalizeWO);
                    VTModule::UnlimitedDelay = false;
                    IsPlaying = false;
                    ended = true;
                    break;
                }

                RenderNextBlock();
                PerformanceMonitor::Frame();
            }
        } catch (...) {
            // C#: "Exception in WOThreadFunc" -> PlayingOff, and the finally.
            AppEvents::PostEvent(EventType::PlayingOff);
            VTModule::UnlimitedDelay = false;
            IsPlaying = false;
            _blockFill = _blockRead = 0;
            ended = true;
        }

        if (done < want) {
            std::memset(buffer + done, SampleBit == 8 ? 0x80 : 0x00, want - done);
            _streamBytes += want - done;
        }
    }

    if (ended && PlaybackEnded)
        PlaybackEnded();

    return bytes;
}

uint64_t WaveOutAPI::TotalSamplesRendered()
{
    auto lock = LockAudio();
    const int frameBytes = FrameBytes();
    return frameBytes > 0 ? _streamBytes / static_cast<uint64_t>(frameBytes) : 0;
}

int WaveOutAPI::TotalSamplesPlayed()
{
    auto lock = LockAudio();
    const int frameBytes = FrameBytes();
    return frameBytes > 0 ? static_cast<int>((_streamBytes - _restartBytes) / static_cast<uint64_t>(frameBytes)) : 0;
}

bool WaveOutAPI::GetPlayPosition(uint64_t streamFrame, std::array<PlayInfo, 3>& result)
{
    auto lock = LockAudio();

    if (PlayGridLength == 0 || PlayGrid.size() < PlayGridLength)
        return false;

    const size_t count = std::min(_blockCount, _blocks.size());

    for (size_t n = 1; n <= count; n++) {
        const BlockRecord& b = _blocks[(_blockCount - n) % _blocks.size()];

        if (streamFrame < b.StreamFrame)
            continue;

        if (streamFrame >= b.StreamFrame + b.Frames)
            return false; // padding after the end, or a newer block not yet reached

        if (b.Generation != _gridGeneration)
            return false;

        const uint32_t tick = b.Tick + static_cast<uint32_t>(streamFrame - b.StreamFrame);

        // Overwritten once tick + PlayGridLength has been rendered.
        if (TickCount - tick > PlayGridLength)
            return false;

        result = PlayGrid[tick % PlayGridLength].Module;
        return true;
    }

    return false;
}

bool WaveOutAPI::GetAudiblePlayPosition(uint64_t queuedBytes, std::array<PlayInfo, 3>& result)
{
    auto lock = LockAudio();
    const int frameBytes = FrameBytes();
    if (frameBytes <= 0)
        return false;

    const uint64_t rendered = _streamBytes / static_cast<uint64_t>(frameBytes);
    const uint64_t queued = queuedBytes / static_cast<uint64_t>(frameBytes);
    if (queued > rendered)
        return false;

    return GetPlayPosition(rendered - queued, result);
}

} // namespace vt
