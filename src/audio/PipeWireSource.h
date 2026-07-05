#pragma once

#include "audio/AudioSource.h"

#include <memory>

namespace geiss4pi {

// Captures whatever is currently playing on the default PipeWire sink -- via
// `stream.capture.sink=true`, the standard PipeWire technique for "listen to
// the sink monitor" -- so Bluetooth A2DP, local playback, or a USB source
// routed to the sink are all visualized without the engine needing to know
// which one is active (docs/architecture.md#audio). Linux/PipeWire only; only
// compiled when libpipewire-0.3 is found (see CMakeLists.txt).
class PipeWireSource : public AudioSource {
public:
    PipeWireSource();
    ~PipeWireSource() override;

    bool start(RingBuffer& out) override;
    void stop() override;
    const char* name() const override { return "pipewire"; }

    // Forward-declared here (not private) so the free C-callback trampoline
    // functions in PipeWireSource.cpp can name this type; `Impl` is still only
    // ever defined and its members accessed within that translation unit.
    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace geiss4pi
