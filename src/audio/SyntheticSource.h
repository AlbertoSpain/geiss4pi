#pragma once

#include "audio/AudioSource.h"

#include <atomic>
#include <thread>

namespace geiss4pi {

// Generates a synthetic 4/4 beat (kick + tone + noise) at a fixed BPM. Useful for
// development and demos without a real audio source.
class SyntheticSource : public AudioSource {
public:
    explicit SyntheticSource(float bpm = 120.f);
    ~SyntheticSource() override;

    bool start(RingBuffer& out) override;
    void stop() override;
    const char* name() const override { return "synthetic"; }

private:
    void run(RingBuffer* out);

    float bpm_;
    std::atomic<bool> running_{false};
    std::thread thread_;
};

} // namespace geiss4pi
