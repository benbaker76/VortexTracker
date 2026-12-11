// The audio device: an SDL3 audio stream that asks for samples as it needs
// them. libvt renders them; this only moves them to the hardware.
#pragma once

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace audio {

class AudioDevice {
public:
    // Fills `frames` frames of interleaved signed 16-bit samples. Called on
    // SDL's audio thread.
    using Render = std::function<void(int16_t* samples, int frames)>;

    ~AudioDevice() { Close(); }

    // The playback devices SDL knows, by name; an empty name is the default.
    static std::vector<std::string> DeviceNames();

    bool Open(const std::string& deviceName, int sampleRate, int channels, Render render);
    void Close();
    bool IsOpen() const { return stream_ != nullptr; }
    void Pause(bool paused);

    int SampleRate() const { return sampleRate_; }
    int Channels() const { return channels_; }
    // Frames handed to SDL since Open, and an estimate of how many of them
    // have been heard: what the editor follows during playback.
    uint64_t FramesRendered() const { return framesRendered_.load(); }
    uint64_t FramesPlayed() const;
    // Bytes handed to SDL that it has not played yet.
    uint64_t QueuedBytes() const;

private:
    static void SDLCALL callback(void* user, SDL_AudioStream* stream, int additional, int total);
    SDL_AudioStream* stream_ = nullptr;
    Render render_;
    int sampleRate_ = 44100;
    int channels_ = 2;
    std::vector<int16_t> scratch_;
    std::atomic<uint64_t> framesRendered_{0};
};

} // namespace audio
