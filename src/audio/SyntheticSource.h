#pragma once

#include "audio/AudioSource.h"

#include <atomic>
#include <cstdint>
#include <thread>

namespace geiss4pi {

// A tiny 4/4 dance track, sample by sample: 8 bars of groove, a 4-bar breakdown
// (no bass, rising noise) and the drop back into the groove, forever. Gives the
// director something to direct without a real audio source.
class SyntheticSong {
public:
    static constexpr int kGrooveBars = 8, kBreakBars = 4;

    explicit SyntheticSong(float bpm) : beatPeriod_(60.0 / bpm) {}
    float next();

private:
    double beatPeriod_;
    double t_ = 0.0;
    uint32_t noise_ = 1234;
};

// Plays SyntheticSong in real time. Useful for development and demos.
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
