#pragma once

#include "audio/AudioSource.h"

#include <SDL.h>

namespace geiss4pi {

// Captures the default system audio input device via SDL2. On the Pi appliance
// this is superseded by a PipeWire source (see docs/architecture.md); on desktop
// this lets the engine react to a real microphone/line-in for development.
class SdlCaptureSource : public AudioSource {
public:
    SdlCaptureSource() = default;
    ~SdlCaptureSource() override;

    bool start(RingBuffer& out) override;
    void stop() override;
    const char* name() const override { return "sdl-capture"; }

private:
    static void audioCallback(void* userdata, Uint8* stream, int len);

    SDL_AudioDeviceID device_ = 0;
    RingBuffer* ring_ = nullptr;
};

} // namespace geiss4pi
