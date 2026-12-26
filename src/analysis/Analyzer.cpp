#include "analysis/Analyzer.h"
#include "analysis/Fft.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace geiss4pi {

namespace {
constexpr size_t kWindowSize = 2048;
constexpr int kSampleRate = 44100;
} // namespace

Analyzer::Analyzer(RingBuffer& ring)
    : ring_(ring), tracker_(static_cast<float>(kSampleRate) / static_cast<float>(kHop)) {
    waveform_.resize(kWindowSize, 0.f);
    window_.resize(kWindowSize, 0.f);
    fftScratch_.resize(kWindowSize);
    magnitude_.resize(kWindowSize / 2 + 1);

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
    std::array<float, kHop> hop;
    while (running_.load(std::memory_order_relaxed)) {
        if (ring_.available() < kHop) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }
        ring_.read(hop.data(), kHop);
        processHop(hop.data());
    }
}

void Analyzer::processHop(const float* samples) {
    // Slide the window: shift left by one hop, append the new one.
    std::copy(window_.begin() + kHop, window_.end(), window_.begin());
    std::copy(samples, samples + kHop, window_.end() - kHop);
    {
        std::lock_guard<std::mutex> lock(waveMutex_);
        waveform_ = window_;
    }
    processWindow(window_);
}

void Analyzer::processWindow(const std::vector<float>& window) {
    std::vector<std::complex<float>>& spectrum = fftScratch_;
    for (size_t i = 0; i < kWindowSize; ++i) {
        spectrum[i] = std::complex<float>(window[i] * hannWindow_[i], 0.f);
    }
    fft(spectrum);

    size_t half = kWindowSize / 2;
    for (size_t bin = 1; bin <= half; ++bin) magnitude_[bin] = std::abs(spectrum[bin]) / static_cast<float>(kWindowSize);

    float bass = 0.f, mid = 0.f, treble = 0.f, total = 0.f;
    for (size_t bin = 1; bin < half; ++bin) {
        float mag = magnitude_[bin];
        float f = static_cast<float>(bin) * kSampleRate / kWindowSize;
        total += mag;
        if (f < 250.f) bass += mag;
        else if (f < 2000.f) mid += mag;
        else if (f < 8000.f) treble += mag;
    }

    // Coarse log-spaced spectrum for the `spectrum` effect: 32 bins covering
    // ~40 Hz to ~16 kHz, each the average magnitude of its frequency range.
    std::array<float, kSpectrumBins> bins{}, bandMags{};
    {
        for (size_t b = 0; b < kSpectrumBins; ++b) {
            auto [bin0, bin1] = spectrumBinRanges_[b];
            float sum = 0.f;
            for (size_t bin = bin0; bin < bin1; ++bin) sum += magnitude_[bin];
            float avg = sum / static_cast<float>(bin1 - bin0);
            bandMags[b] = avg;
            bins[b] = std::clamp(avg * 20.f, 0.f, 1.f);
        }
        std::lock_guard<std::mutex> lock(waveMutex_);
        spectrum_ = bins;
    }

    // Adaptive gain: normalize against a slowly-decaying peak per band instead
    // of a fixed scale factor. A fixed factor either saturates (pins at 1.0
    // regardless of the music, breaking beat detection and making the beat
    // flash strobe constantly -- a real, confirmed bug) or under-reads,
    // depending on source loudness; this self-calibrates to whatever is
    // actually playing.
    const float peakDecay = 0.99975f; // ~46s time constant at one update/12ms hop
    peakBass_ = std::max(bass, peakBass_ * peakDecay);
    peakMid_ = std::max(mid, peakMid_ * peakDecay);
    peakTreble_ = std::max(treble, peakTreble_ * peakDecay);
    peakTotal_ = std::max(total, peakTotal_ * peakDecay);

    auto normalize = [](float v, float peak) { return std::clamp(v / std::max(peak, 1e-6f), 0.f, 1.f); };
    float bassN = normalize(bass, peakBass_);
    float midN = normalize(mid, peakMid_);
    float trebleN = normalize(treble, peakTreble_);
    float energyN = normalize(total, peakTotal_);

    const MusicTracker::Output& t = tracker_.process(bandMags);

    MusicalState s;
    s.bass = bassN;
    s.mid = midN;
    s.treble = trebleN;
    s.energy = energyN;
    s.bpm = t.bpm;
    s.beatCount = t.beatCount;
    s.barCount = t.barCount;
    s.dropCount = t.dropCount;
    s.sectionCount = t.sectionCount;
    s.beatStrength = t.beatStrength;
    s.hitCount = t.hitCount;
    s.hitStrength = t.hitStrength;
    s.beatInBar = t.beatInBar;
    s.locked = t.locked;
    s.breakdown = t.breakdown;
    s.drive = t.drive;
    s.tension = t.tension;
    state_.write(s);
}

} // namespace geiss4pi
