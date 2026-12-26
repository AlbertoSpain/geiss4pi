#pragma once

#include "analysis/MusicTracker.h"
#include "audio/RingBuffer.h"
#include "geiss4pi/Types.h"

#include <array>
#include <atomic>
#include <complex>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace geiss4pi {

// Consumes PCM from a RingBuffer on its own thread: runs an FFT per analysis
// window, extracts band energies, tracks beats and song structure (MusicTracker),
// and publishes a MusicalState snapshot. Also keeps a raw waveform snapshot for the renderer's
// seed pass, and a coarse log-spaced spectrum snapshot for the `spectrum` effect
// (mutex-protected; read once per video frame, not perf-critical).
class Analyzer {
public:
    static constexpr size_t kSpectrumBins = 32;

    explicit Analyzer(RingBuffer& ring);
    ~Analyzer();

    void start();
    void stop();

    // Analyzes the next kHop samples on the calling thread: what the worker
    // does for every hop, exposed for offline runs (--selftest music).
    static constexpr size_t kHop = 512; // ~12 ms: fine enough to place a beat
    void processHop(const float* samples);

    MusicalState state() const { return state_.read(); }
    // Fills a caller-owned buffer (reused across frames) instead of returning
    // a fresh vector: this runs once per rendered frame, and an 8 KB
    // allocation per frame is avoidable churn on the Pi.
    void waveformSnapshot(std::vector<float>& out) const;
    std::array<float, kSpectrumBins> spectrumSnapshot() const;

private:
    void run();
    void processWindow(const std::vector<float>& window);

    RingBuffer& ring_;
    std::thread thread_;
    std::atomic<bool> running_{false};

    // Constant per-window data, precomputed once in the constructor (they
    // were being recomputed on every hop): Hann coefficients, the log-spaced
    // FFT-bin range per spectrum bin, and the FFT work buffer.
    std::vector<float> hannWindow_;
    std::array<std::pair<size_t, size_t>, kSpectrumBins> spectrumBinRanges_;
    std::vector<std::complex<float>> fftScratch_;
    std::vector<float> window_; // sliding analysis window
    std::vector<float> magnitude_;

    SeqLock<MusicalState> state_;

    mutable std::mutex waveMutex_;
    std::vector<float> waveform_;
    std::array<float, kSpectrumBins> spectrum_{};

    MusicTracker tracker_;

    // Adaptive gain: a slowly-decaying peak per band, used to normalize raw
    // FFT magnitude sums instead of a fixed scale factor. A fixed factor
    // saturates (or under-reads) depending on source loudness -- this makes
    // bass/mid/treble/energy self-calibrate to whatever is actually playing.
    float peakBass_ = 1e-4f;
    float peakMid_ = 1e-4f;
    float peakTreble_ = 1e-4f;
    float peakTotal_ = 1e-4f;
};

} // namespace geiss4pi
