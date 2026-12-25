#include "audio/SdlCaptureSource.h"

namespace geiss4pi {

SdlCaptureSource::~SdlCaptureSource() { stop(); }

void SdlCaptureSource::audioCallback(void* userdata, Uint8* stream, int len) {
    auto* self = static_cast<SdlCaptureSource*>(userdata);
    const float* samples = reinterpret_cast<const float*>(stream);
    size_t count = static_cast<size_t>(len) / sizeof(float);
    if (self->ring_) self->ring_->write(samples, count);
}

bool SdlCaptureSource::start(RingBuffer& out) {
    ring_ = &out;

    // Initialized here rather than with video so the appliance (PipeWireSource)
    // doesn't keep an idle SDL connection to the audio daemon.
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;

    SDL_AudioSpec want{};
    SDL_AudioSpec have{};
    want.freq = 44100;
    want.format = AUDIO_F32SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = audioCallback;
    want.userdata = this;

    device_ = SDL_OpenAudioDevice(nullptr, SDL_TRUE, &want, &have, 0);
    if (device_ == 0) return false;

    SDL_PauseAudioDevice(device_, 0);
    return true;
}

void SdlCaptureSource::stop() {
    if (device_) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
}

} // namespace geiss4pi
