// The web build's audio output: an AudioWorklet fed from the main thread.
//
// No pthreads, so no SharedArrayBuffer: the page (Module.vortexAudio in
// app/web/vortex_pre.js) makes an AudioContext at the engine's rate and an
// AudioWorkletNode before main. The worklet reports what it holds after
// every couple of render quanta; the page then renders more on the main
// thread (vt_web_audio_render -> the Render callback, i.e. libvt) to keep the
// queue at its target depth (70 ms; ?latency=ms) and posts the chunk over.
// The pump is driven by the worklet's messages, so it does not depend on
// requestAnimationFrame (stopped in background tabs).
//
// AudioDevice uses this on the web when the page has the worklet (Available)
// and falls back to SDL's Web Audio (a ScriptProcessorNode) when it has not
// (no AudioWorklet, insecure context, ?audio=sdl). Same shape as AudioDevice.
#pragma once

#ifdef __EMSCRIPTEN__

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace audio {

class AudioWeb {
public:
    using Render = std::function<void(int16_t* samples, int frames)>;

    ~AudioWeb() { Close(); }

    // The page made the worklet output (decided before main).
    static bool Available();

    bool Open(const std::string& deviceName, int sampleRate, int channels, Render render);
    void Close();
    bool IsOpen() const { return open_; }
    void Pause(bool paused);

    int SampleRate() const { return sampleRate_; }
    int Channels() const { return channels_; }
    uint64_t FramesRendered() const { return framesRendered_; }
    uint64_t FramesPlayed() const;
    // Rendered but not heard yet: the worklet's queue, what is on its way to
    // it, and the context's own output latency.
    uint64_t QueuedBytes() const;

    // vt_web_audio_render: `frames` frames, interleaved float.
    float* RenderFloat(int frames);

private:
    Render render_;
    bool open_ = false;
    bool paused_ = false;
    int sampleRate_ = 44100;
    int channels_ = 2;
    uint64_t framesRendered_ = 0;
    std::vector<int16_t> pcm_;
    std::vector<float> out_;
};

} // namespace audio

#endif // __EMSCRIPTEN__
