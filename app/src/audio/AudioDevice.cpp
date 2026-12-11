#include "audio/AudioDevice.h"

#include <algorithm>

namespace audio {

std::vector<std::string> AudioDevice::DeviceNames()
{
    std::vector<std::string> names;
    int count = 0;
    SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
    for (int i = 0; ids && i < count; i++) {
        const char* name = SDL_GetAudioDeviceName(ids[i]);
        names.emplace_back(name ? name : "");
    }
    SDL_free(ids);
    return names;
}

bool AudioDevice::Open(const std::string& deviceName, int sampleRate, int channels, int bits, Render render)
{
    Close();
#ifdef __EMSCRIPTEN__
    // the AudioWorklet takes 16-bit samples
    if (bits == 16 && AudioWeb::Available() &&
        web_.Open(deviceName, sampleRate, channels,
                  [render](int16_t* samples, int frames) { render(reinterpret_cast<uint8_t*>(samples), frames); })) {
        sampleRate_ = sampleRate;
        channels_ = channels;
        bytesPerSample_ = 2;
        return true;
    }
#endif
    SDL_AudioDeviceID device = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    if (!deviceName.empty()) {
        int count = 0;
        SDL_AudioDeviceID* ids = SDL_GetAudioPlaybackDevices(&count);
        for (int i = 0; ids && i < count; i++) {
            const char* name = SDL_GetAudioDeviceName(ids[i]);
            if (name && deviceName == name)
                device = ids[i];
        }
        SDL_free(ids);
    }
    const SDL_AudioFormat format = bits == 8 ? SDL_AUDIO_U8 : bits == 32 ? SDL_AUDIO_S32 : SDL_AUDIO_S16;
    SDL_AudioSpec spec{format, channels, sampleRate};
    render_ = std::move(render);
    sampleRate_ = sampleRate;
    channels_ = channels;
    bytesPerSample_ = bits == 8 ? 1 : bits == 32 ? 4 : 2;
    framesRendered_ = 0;
    stream_ = SDL_OpenAudioDeviceStream(device, &spec, &AudioDevice::callback, this);
    if (!stream_) {
        SDL_Log("audio: %s", SDL_GetError());
        return false;
    }
    SDL_ResumeAudioStreamDevice(stream_);
    return true;
}

bool AudioDevice::IsOpen() const
{
#ifdef __EMSCRIPTEN__
    if (web_.IsOpen())
        return true;
#endif
    return stream_ != nullptr;
}

void AudioDevice::Close()
{
#ifdef __EMSCRIPTEN__
    web_.Close();
#endif
    if (stream_) {
        SDL_DestroyAudioStream(stream_);
        stream_ = nullptr;
    }
}

void AudioDevice::Pause(bool paused)
{
#ifdef __EMSCRIPTEN__
    if (web_.IsOpen()) {
        web_.Pause(paused);
        return;
    }
#endif
    if (!stream_)
        return;
    if (paused)
        SDL_PauseAudioStreamDevice(stream_);
    else
        SDL_ResumeAudioStreamDevice(stream_);
}

uint64_t AudioDevice::FramesRendered() const
{
#ifdef __EMSCRIPTEN__
    if (web_.IsOpen())
        return web_.FramesRendered();
#endif
    return framesRendered_.load();
}

uint64_t AudioDevice::FramesPlayed() const
{
#ifdef __EMSCRIPTEN__
    if (web_.IsOpen())
        return web_.FramesPlayed();
#endif
    if (!stream_)
        return 0;
    // what SDL still holds has not been heard yet
    const int queued = SDL_GetAudioStreamQueued(stream_);
    const uint64_t queuedFrames =
        queued > 0 ? static_cast<uint64_t>(queued) / static_cast<uint64_t>(bytesPerSample_ * channels_) : 0;
    const uint64_t rendered = framesRendered_.load();
    return rendered > queuedFrames ? rendered - queuedFrames : 0;
}

uint64_t AudioDevice::QueuedBytes() const
{
#ifdef __EMSCRIPTEN__
    if (web_.IsOpen())
        return web_.QueuedBytes();
#endif
    if (!stream_)
        return 0;
    const int queued = SDL_GetAudioStreamQueued(stream_);
    return queued > 0 ? static_cast<uint64_t>(queued) : 0;
}

void SDLCALL AudioDevice::callback(void* user, SDL_AudioStream* stream, int additional, int /*total*/)
{
    auto* self = static_cast<AudioDevice*>(user);
    if (additional <= 0)
        return;
    const int frameBytes = self->bytesPerSample_ * self->channels_;
    const int frames = (additional + frameBytes - 1) / frameBytes;
    self->scratch_.resize(static_cast<size_t>(frames) * static_cast<size_t>(frameBytes));
    if (self->render_)
        self->render_(self->scratch_.data(), frames);
    else
        std::fill(self->scratch_.begin(), self->scratch_.end(), static_cast<uint8_t>(self->bytesPerSample_ == 1 ? 0x80 : 0));
    SDL_PutAudioStreamData(stream, self->scratch_.data(), frames * frameBytes);
    self->framesRendered_ += static_cast<uint64_t>(frames);
}

} // namespace audio
