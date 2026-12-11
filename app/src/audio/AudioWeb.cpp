// The AudioWorklet output (see AudioWeb.h). Page side: Module.vortexAudio in
// app/web/vortex_pre.js.
#ifdef __EMSCRIPTEN__

#include "audio/AudioWeb.h"

#include <emscripten.h>

#include <SDL3/SDL.h>

#include <algorithm>

namespace audio {

namespace {
AudioWeb* g_active = nullptr;  // the output the page pumps
} // namespace

EM_JS(int, js_audio_available, (), {
    var a = Module['vortexAudio'];
    return a && a.mode === 'worklet' ? 1 : 0;
});
EM_JS(int, js_audio_open, (int rate, int channels), {
    var a = Module['vortexAudio'];
    return a ? a.openOutput(rate, channels) | 0 : 0;
});
EM_JS(void, js_audio_close, (), {
    var a = Module['vortexAudio'];
    if (a) a.closeOutput();
});
EM_JS(void, js_audio_run, (int on), {
    var a = Module['vortexAudio'];
    if (a) a.run(on);
});
EM_JS(int, js_audio_delay, (), {
    var a = Module['vortexAudio'];
    return a ? a.delayFrames() | 0 : 0;
});

bool AudioWeb::Available() { return js_audio_available() != 0; }

bool AudioWeb::Open(const std::string&, int sampleRate, int channels, Render render)
{
    Close();
    render_ = std::move(render);
    sampleRate_ = sampleRate;
    channels_ = channels == 1 ? 1 : 2;
    framesRendered_ = 0;
    paused_ = false;
    g_active = this;
    if (!js_audio_open(sampleRate_, channels_)) {
        g_active = nullptr;
        return false;
    }
    open_ = true;
    SDL_Log("audio: AudioWorklet output, %d Hz, %d channel(s)", sampleRate_, channels_);
    return true;
}

void AudioWeb::Close()
{
    if (!open_)
        return;
    js_audio_close();
    open_ = false;
    if (g_active == this)
        g_active = nullptr;
}

void AudioWeb::Pause(bool paused)
{
    if (!open_ || paused == paused_)
        return;
    paused_ = paused;
    js_audio_run(paused ? 0 : 1);
}

uint64_t AudioWeb::FramesPlayed() const
{
    const uint64_t queued = QueuedBytes() / (sizeof(int16_t) * channels_);
    return framesRendered_ > queued ? framesRendered_ - queued : 0;
}

uint64_t AudioWeb::QueuedBytes() const
{
    if (!open_)
        return 0;
    const int frames = js_audio_delay();
    return frames > 0 ? static_cast<uint64_t>(frames) * sizeof(int16_t) * channels_ : 0;
}

float* AudioWeb::RenderFloat(int frames)
{
    if (frames <= 0)
        return nullptr;
    const size_t n = static_cast<size_t>(frames) * channels_;
    pcm_.resize(n);
    out_.resize(n);
    if (render_)
        render_(pcm_.data(), frames);
    else
        std::fill(pcm_.begin(), pcm_.end(), int16_t{0});
    for (size_t i = 0; i < n; i++)
        out_[i] = static_cast<float>(pcm_[i]) * (1.0f / 32768.0f);
    framesRendered_ += static_cast<uint64_t>(frames);
    return out_.data();
}

} // namespace audio

// The page's pump: `frames` frames, or 0 when no output is open (or paused).
extern "C" EMSCRIPTEN_KEEPALIVE float* vt_web_audio_render(int frames)
{
    audio::AudioWeb* a = audio::g_active;
    if (!a || !a->IsOpen())
        return nullptr;
    return a->RenderFloat(frames);
}

#endif // __EMSCRIPTEN__
