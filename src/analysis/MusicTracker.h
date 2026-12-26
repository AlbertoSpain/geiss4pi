#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace geiss4pi {

// Turns a stream of coarse spectra into musical *events*: a beat grid that
// keeps ticking in tempo, the bar it sits in, and the song's structure
// (breakdowns, build-ups, drops, section changes). Pure and single-threaded:
// the Analyzer feeds it one hop at a time. See docs/ai-director.md.
class MusicTracker {
public:
    static constexpr size_t kBands = 32;

    struct Output {
        uint32_t beatCount = 0;
        float beatStrength = 0.f; // how hard the drums hit on it, 0..1
        int beatInBar = 0;        // 0 = downbeat (4/4 assumed)
        uint32_t barCount = 0;
        float bpm = 0.f;
        bool locked = false; // beats come from the tempo grid, not raw onsets

        uint32_t hitCount = 0;   // an attack that stands out from the usual beat
        float hitStrength = 0.f; // by how much, 0..1

        uint32_t dropCount = 0;    // bass slammed back in after a breakdown
        uint32_t sectionCount = 0; // the sound changed character
        bool breakdown = false;    // the bass has been gone for a while
        float drive = 0.f;         // slow loudness relative to this song, 0..1
        float tension = 0.f;       // 0..1, rises through a build-up
    };

    explicit MusicTracker(float hopsPerSecond);

    // `mag`: mean linear magnitude per log-spaced band, ~40 Hz to ~16 kHz.
    const Output& process(const std::array<float, kBands>& mag);

private:
    void updateTempo();
    void updatePhase();
    void fireBeat(float strength);
    void updateHits(float flux);
    void updateStructure(const std::array<float, kBands>& logMag, float low, float total);
    float combAt(const std::vector<float>& env, double age) const;

    const float rate_; // hops per second
    Output out_;
    uint64_t hop_ = 0;

    // Onset envelope (log-spectral flux, bass counted extra), ring buffer.
    std::vector<float> env_;
    std::vector<float> phaseEnv_; // same, kick-weighted: off-beat hats must not win
    std::array<std::array<float, kBands>, 2> prevLog_{};
    float envMean_ = 0.f, envPower_ = 1e-6f;
    float lowMean_ = 0.f, lowPower_ = 1e-6f;
    float lowFluxPeak_ = 1e-3f;
    float hitRef_ = 0.f;    // how hard this song normally hits, per half second
    float hitWindow_ = 0.f; // hardest attack in the current half second
    int hitHops_ = 0, sinceHit_ = 0;
    float lowHit_ = 0.f; // recent bass onset, decays within ~a sixteenth

    std::vector<float> acf_;
    std::vector<float> tempoScore_; // one per candidate tempo
    float confidence_ = 0.f;
    double period_ = 0.0;   // hops per beat
    double nextBeat_ = 0.0; // in hops
    int phaseMisses_ = 0;
    double lastBeatHop_ = -1e9;

    std::array<float, 4> barScore_{};
    int beatIndex_ = 0;
    int barOffset_ = 0;
    std::array<float, kBands> beatSpec_{}, prevBeatSpec_{};
    int beatSpecHops_ = 0;

    float lowFast_ = 0.f, lowSlow_ = 0.f, lowRef_ = 1e-4f;
    float totalSlow_ = 0.f, totalRef_ = 1e-4f;
    float breakSeconds_ = 0.f, sinceDrop_ = 1e9f, sinceSection_ = 0.f, silentSeconds_ = 0.f;
    float highSlow_ = 0.f, highFloor_ = 0.f;

    std::vector<std::array<float, kBands>> ticks_; // log spectra, 8 per second
    std::array<float, kBands> tickAcc_{};
    int tickHops_ = 0;
    size_t tickCount_ = 0;
};

} // namespace geiss4pi
