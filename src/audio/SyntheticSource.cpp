#include "audio/SyntheticSource.h"

#include <chrono>
#include <cmath>
#include <random>

namespace geiss4pi {

namespace {
constexpr int kSampleRate = 44100;
constexpr int kChunkSamples = 441; // 10 ms
} // namespace

SyntheticSource::SyntheticSource(float bpm) : bpm_(bpm) {}

SyntheticSource::~SyntheticSource() { stop(); }

bool SyntheticSource::start(RingBuffer& out) {
    if (running_.exchange(true)) return false;
    thread_ = std::thread(&SyntheticSource::run, this, &out);
    return true;
}

void SyntheticSource::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
}

void SyntheticSource::run(RingBuffer* out) {
    std::mt19937 rng(1234);
    std::uniform_real_distribution<float> noise(-1.f, 1.f);

    const double beatPeriod = 60.0 / bpm_;
    double t = 0.0;
    float chunk[kChunkSamples];

    auto next = std::chrono::steady_clock::now();
    const auto chunkDuration = std::chrono::microseconds(
        static_cast<long>(1'000'000.0 * kChunkSamples / kSampleRate));

    while (running_.load(std::memory_order_relaxed)) {
        for (int i = 0; i < kChunkSamples; ++i) {
            double phase = std::fmod(t, beatPeriod) / beatPeriod; // 0..1 within the beat
            float kick = static_cast<float>(std::exp(-phase * 30.0) *
                                             std::sin(2.0 * M_PI * 60.0 * t));
            float tone = 0.15f * static_cast<float>(std::sin(2.0 * M_PI * 220.0 * t));
            float n = 0.05f * noise(rng);
            chunk[i] = std::tanh(kick * 0.9f + tone + n);
            t += 1.0 / kSampleRate;
        }
        out->write(chunk, kChunkSamples);

        next += chunkDuration;
        std::this_thread::sleep_until(next);
    }
}

} // namespace geiss4pi
