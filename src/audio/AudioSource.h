#pragma once

#include "audio/RingBuffer.h"

namespace geiss4pi {

// Abstraction over "wherever audio comes from" (see docs/architecture.md #audio).
// Implementations push mono float PCM at 44.1 kHz into the shared ring buffer.
class AudioSource {
public:
    virtual ~AudioSource() = default;
    virtual bool start(RingBuffer& out) = 0;
    virtual void stop() = 0;
    virtual const char* name() const = 0;
};

} // namespace geiss4pi
