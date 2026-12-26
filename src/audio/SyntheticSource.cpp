#include "audio/SyntheticSource.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace geiss4pi {

namespace {
constexpr int kSampleRate = 44100;
constexpr int kChunkSamples = 441; // 10 ms
} // namespace

float SyntheticSong::next() {
    const double bar = 4.0 * beatPeriod_;
    const double inSection = std::fmod(t_, (kGrooveBars + kBreakBars) * bar) - kGrooveBars * bar;
    const bool breakdown = inSection >= 0.0;
    const double beatT = std::fmod(t_, beatPeriod_);
    const double backbeatT = std::fmod(t_ + beatPeriod_, 2.0 * beatPeriod_);
    const double hatT = std::fmod(t_ + 0.5 * beatPeriod_, beatPeriod_);
    auto osc = [this](double hz) { return std::sin(2.0 * M_PI * hz * t_); };

    noise_ = noise_ * 1664525u + 1013904223u;
    double noise = static_cast<double>(noise_ >> 8) / static_cast<double>(1u << 23) - 1.0;
    static const double kRoots[4] = {220.0, 174.6, 261.6, 196.0};
    double root = kRoots[static_cast<int>(t_ / bar) % 4];

    double x = 0.07 * (osc(root) + osc(root * 1.5)) + 0.07 * std::exp(-hatT * 50.0) * noise;
    if (breakdown) {
        double u = inSection / (kBreakBars * bar);
        x += 0.2 * u * u * noise;
    } else {
        x += 0.9 * std::exp(-beatT * 15.0) * std::sin(2.0 * M_PI * 55.0 * beatT);
        x += 0.2 * osc(root / 4.0) * std::min(1.0, 2.0 * beatT / beatPeriod_);
        x += 0.2 * std::exp(-backbeatT * 20.0) * noise;
    }
    t_ += 1.0 / kSampleRate;
    return static_cast<float>(std::tanh(x));
}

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
    SyntheticSong song(bpm_);
    float chunk[kChunkSamples];

    auto next = std::chrono::steady_clock::now();
    const auto chunkDuration = std::chrono::microseconds(
        static_cast<long>(1'000'000.0 * kChunkSamples / kSampleRate));

    while (running_.load(std::memory_order_relaxed)) {
        for (float& sample : chunk) sample = song.next();
        out->write(chunk, kChunkSamples);

        next += chunkDuration;
        std::this_thread::sleep_until(next);
    }
}

} // namespace geiss4pi
