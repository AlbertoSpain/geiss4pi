#pragma once

#include "audio/RingBuffer.h"
#include "geiss4pi/Types.h"

#include <array>
#include <atomic>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace geiss4pi {

// Consumes PCM from a RingBuffer on its own thread: runs an FFT per analysis
// window, extracts band energies, detects beats and estimates BPM, and publishes
// a MusicalState snapshot. Also keeps a raw waveform snapshot for the renderer's
// seed pass, and a coarse log-spaced spectrum snapshot for the `spectrum` effect
// (mutex-protected; read once per video frame, not perf-critical).
class Analyzer {
public:
    static constexpr size_t kSpectrumBins = 32;

    explicit Analyzer(RingBuffer& ring);
    ~Analyzer();

    void start();
    void stop();

    MusicalState state() const { return state_.read(); }
    std::vector<float> waveformSnapshot() const;
    std::array<float, kSpectrumBins> spectrumSnapshot() const;

private:
    void run();
    void processWindow(const std::vector<float>& window);

    RingBuffer& ring_;
    std::thread thread_;
    std::atomic<bool> running_{false};

    SeqLock<MusicalState> state_;

    mutable std::mutex waveMutex_;
    std::vector<float> waveform_;
    std::array<float, kSpectrumBins> spectrum_{};

    // Beat/BPM detection state (bass-energy transient vs. adaptive threshold).
    float energyAvg_ = 0.f;
    float energyVar_ = 0.f;
    std::deque<double> beatIntervals_;
    double lastBeatT_ = -1.0;
    double clock_ = 0.0;

    // Adaptive gain: a slowly-decaying peak per band, used to normalize raw
    // FFT magnitude sums instead of a fixed scale factor. A fixed factor
    // saturates (or under-reads) depending on source loudness -- this makes
    // bass/mid/treble/energy self-calibrate to whatever is actually playing.
    float peakBass_ = 1e-4f;
    float peakMid_ = 1e-4f;
    float peakTreble_ = 1e-4f;
    float peakTotal_ = 1e-4f;

    // Spectral novelty state: a slow-moving spectrum baseline compared against
    // a short-term-smoothed snapshot (not the instantaneous one -- see
    // MusicalState::novelty) so per-beat transients aren't mistaken for
    // section changes.
    std::array<float, kSpectrumBins> spectrumBaseline_{};
    std::array<float, kSpectrumBins> spectrumShortTerm_{};
    bool spectrumBaselineInit_ = false;
};

} // namespace geiss4pi
