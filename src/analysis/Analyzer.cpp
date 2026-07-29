#include "analysis/Analyzer.h"
#include "analysis/Fft.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace geiss4pi {

namespace {
constexpr size_t kWindowSize = 2048;
constexpr size_t kHop = 1024;
constexpr int kSampleRate = 44100;
constexpr float kRefractorySeconds = 0.2f;
constexpr size_t kMaxBeatHistory = 16;
} // namespace

Analyzer::Analyzer(RingBuffer& ring) : ring_(ring) {
    waveform_.resize(kWindowSize, 0.f);
    fftScratch_.resize(kWindowSize);

    hannWindow_.resize(kWindowSize);
    for (size_t i = 0; i < kWindowSize; ++i) {
        hannWindow_[i] = 0.5f - 0.5f * std::cos(2.f * static_cast<float>(M_PI) * i / (kWindowSize - 1));
    }

    // Log-spaced bin ranges for the coarse spectrum: ~40 Hz to ~16 kHz.
    const float fMin = 40.f, fMax = 16000.f;
    const size_t half = kWindowSize / 2;
    for (size_t b = 0; b < kSpectrumBins; ++b) {
        float f0 = fMin * std::pow(fMax / fMin, static_cast<float>(b) / kSpectrumBins);
        float f1 = fMin * std::pow(fMax / fMin, static_cast<float>(b + 1) / kSpectrumBins);
        size_t bin0 = std::max<size_t>(1, static_cast<size_t>(f0 * kWindowSize / kSampleRate));
        size_t bin1 = std::min(half, std::max(bin0 + 1, static_cast<size_t>(f1 * kWindowSize / kSampleRate)));
        spectrumBinRanges_[b] = {bin0, bin1};
    }
}

Analyzer::~Analyzer() { stop(); }

void Analyzer::start() {
    if (running_.exchange(true)) return;
    thread_ = std::thread(&Analyzer::run, this);
}

void Analyzer::stop() {
    if (!running_.exchange(false)) return;
    if (thread_.joinable()) thread_.join();
}

void Analyzer::waveformSnapshot(std::vector<float>& out) const {
    std::lock_guard<std::mutex> lock(waveMutex_);
    out.assign(waveform_.begin(), waveform_.end());
}

std::array<float, Analyzer::kSpectrumBins> Analyzer::spectrumSnapshot() const {
    std::lock_guard<std::mutex> lock(waveMutex_);
    return spectrum_;
}

void Analyzer::run() {
    std::vector<float> window(kWindowSize, 0.f);

    while (running_.load(std::memory_order_relaxed)) {
        if (ring_.available() < kHop) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }

        // Slide the window: shift left by one hop, read the new hop into the tail.
        std::copy(window.begin() + kHop, window.end(), window.begin());
        ring_.read(window.data() + (kWindowSize - kHop), kHop);

        {
            std::lock_guard<std::mutex> lock(waveMutex_);
            waveform_ = window;
        }

        processWindow(window);
    }
}

void Analyzer::processWindow(const std::vector<float>& window) {
    std::vector<std::complex<float>>& spectrum = fftScratch_;
    for (size_t i = 0; i < kWindowSize; ++i) {
        spectrum[i] = std::complex<float>(window[i] * hannWindow_[i], 0.f);
    }
    fft(spectrum);

    auto binFreq = [](size_t bin) { return static_cast<float>(bin) * kSampleRate / kWindowSize; };

    float bass = 0.f, mid = 0.f, treble = 0.f, total = 0.f;
    size_t half = kWindowSize / 2;
    for (size_t bin = 1; bin < half; ++bin) {
        float mag = std::abs(spectrum[bin]) / static_cast<float>(kWindowSize);
        float f = binFreq(bin);
        total += mag;
        if (f < 250.f) bass += mag;
        else if (f < 2000.f) mid += mag;
        else if (f < 8000.f) treble += mag;
    }

    // Coarse log-spaced spectrum for the `spectrum` effect: 32 bins covering
    // ~40 Hz to ~16 kHz, each the average magnitude of its frequency range.
    std::array<float, kSpectrumBins> bins{};
    {
        for (size_t b = 0; b < kSpectrumBins; ++b) {
            auto [bin0, bin1] = spectrumBinRanges_[b];
            float sum = 0.f;
            for (size_t bin = bin0; bin < bin1; ++bin) sum += std::abs(spectrum[bin]) / static_cast<float>(kWindowSize);
            float avg = sum / static_cast<float>(bin1 - bin0);
            bins[b] = std::clamp(avg * 20.f, 0.f, 1.f);
        }
        std::lock_guard<std::mutex> lock(waveMutex_);
        spectrum_ = bins;
    }

    // Spectral novelty: mean absolute difference between a short-term-smoothed
    // spectrum and a slow-moving baseline. Comparing the *smoothed* shape (not
    // the instantaneous one) matters: per-beat bass transients otherwise look
    // identical to a genuine section change and trigger constantly (this was
    // a real bug -- confirmed by presets cycling every ~8s on synthetic
    // audio). Section changes (intro->chorus etc.) show up as a spike here
    // (docs/ai-director.md). Skipped on the very first window so a
    // zero-initialized baseline doesn't look like a spike.
    const float shortTermAlpha = 0.08f; // ~1 beat's worth of smoothing at typical tempos
    const float baselineAlpha = 0.02f;  // much slower -- the "recent normal" shape
    float novelty = 0.f;
    if (!spectrumBaselineInit_) {
        spectrumBaseline_ = bins;
        spectrumShortTerm_ = bins;
        spectrumBaselineInit_ = true;
    } else {
        for (size_t b = 0; b < kSpectrumBins; ++b) {
            spectrumShortTerm_[b] = (1.f - shortTermAlpha) * spectrumShortTerm_[b] + shortTermAlpha * bins[b];
        }
        for (size_t b = 0; b < kSpectrumBins; ++b) novelty += std::abs(spectrumShortTerm_[b] - spectrumBaseline_[b]);
        novelty /= static_cast<float>(kSpectrumBins);
    }
    for (size_t b = 0; b < kSpectrumBins; ++b) {
        spectrumBaseline_[b] = (1.f - baselineAlpha) * spectrumBaseline_[b] + baselineAlpha * bins[b];
    }

    // Adaptive gain: normalize against a slowly-decaying peak per band instead
    // of a fixed scale factor. A fixed factor either saturates (pins at 1.0
    // regardless of the music, breaking beat detection and making the beat
    // flash strobe constantly -- a real, confirmed bug) or under-reads,
    // depending on source loudness; this self-calibrates to whatever is
    // actually playing.
    const float peakDecay = 0.9995f; // ~46s time constant at one update/23ms hop
    peakBass_ = std::max(bass, peakBass_ * peakDecay);
    peakMid_ = std::max(mid, peakMid_ * peakDecay);
    peakTreble_ = std::max(treble, peakTreble_ * peakDecay);
    peakTotal_ = std::max(total, peakTotal_ * peakDecay);

    auto normalize = [](float v, float peak) { return std::clamp(v / std::max(peak, 1e-6f), 0.f, 1.f); };
    float bassN = normalize(bass, peakBass_);
    float midN = normalize(mid, peakMid_);
    float trebleN = normalize(treble, peakTreble_);
    float energyN = normalize(total, peakTotal_);

    // Beat detection: bass transient vs. adaptive average, with refractory period.
    const float alpha = 0.05f;
    energyAvg_ = (1.f - alpha) * energyAvg_ + alpha * bassN;
    float diff = bassN - energyAvg_;
    energyVar_ = (1.f - alpha) * energyVar_ + alpha * diff * diff;
    float threshold = energyAvg_ + 1.5f * std::sqrt(std::max(energyVar_, 1e-6f));

    clock_ += static_cast<double>(kHop) / kSampleRate;
    bool beat = false;
    if (bassN > threshold && bassN > 0.15f && (clock_ - lastBeatT_) > kRefractorySeconds) {
        beat = true;
        if (lastBeatT_ >= 0.0) {
            beatIntervals_.push_back(clock_ - lastBeatT_);
            if (beatIntervals_.size() > kMaxBeatHistory) beatIntervals_.pop_front();
        }
        lastBeatT_ = clock_;
    }

    float bpm = 0.f;
    if (!beatIntervals_.empty()) {
        std::vector<double> sorted(beatIntervals_.begin(), beatIntervals_.end());
        std::sort(sorted.begin(), sorted.end());
        double median = sorted[sorted.size() / 2];
        if (median > 0.01) bpm = static_cast<float>(60.0 / median);
    }

    MusicalState s;
    s.novelty = novelty;
    s.bass = bassN;
    s.mid = midN;
    s.treble = trebleN;
    s.energy = energyN;
    s.beat = beat;
    s.bpm = bpm;
    state_.write(s);
}

} // namespace geiss4pi
