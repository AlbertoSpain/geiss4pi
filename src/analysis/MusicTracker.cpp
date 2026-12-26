#include "analysis/MusicTracker.h"

#include <algorithm>
#include <cmath>

namespace geiss4pi {

namespace {
constexpr size_t kEnvSize = 1024; // ~12 s at 86 hops/s; power of two
constexpr size_t kLowBands = 7;   // 40-150 Hz: kick and bass
constexpr size_t kHighBand = 19;  // from ~1.4 kHz: hats, risers, vocals' air
constexpr float kMinBpm = 70.f, kMaxBpm = 190.f, kBpmStep = 0.5f;
constexpr uint64_t kTempoInterval = 32; // hops between tempo/phase updates
constexpr float kLockConfidence = 0.16f, kUnlockConfidence = 0.08f;
constexpr float kTicksPerSecond = 8.f;
constexpr size_t kRecentTicks = 5, kReferenceTicks = 48;

float smoothing(float seconds, float rate) { return 1.f - std::exp(-1.f / (seconds * rate)); }
} // namespace

MusicTracker::MusicTracker(float hopsPerSecond)
    : rate_(hopsPerSecond),
      env_(kEnvSize, 0.f),
      phaseEnv_(kEnvSize, 0.f),
      acf_(static_cast<size_t>(4.f * 60.f * hopsPerSecond / kMinBpm) + 3, 0.f),
      tempoScore_(static_cast<size_t>((kMaxBpm - kMinBpm) / kBpmStep) + 1, 0.f),
      ticks_(kRecentTicks + kReferenceTicks) {}

// Energy a decaying pulse train collects from `env`, with its latest pulse
// `age` hops ago and one more every beat before that.
float MusicTracker::combAt(const std::vector<float>& env, double age) const {
    float sum = 0.f, w = 1.f;
    for (double t = age; t < 6.0 * rate_ && t + 1 < static_cast<double>(hop_); t += period_, w *= 0.9f) {
        size_t whole = static_cast<size_t>(t);
        float frac = static_cast<float>(t - static_cast<double>(whole));
        float a = env[(hop_ - whole) & (kEnvSize - 1)];
        float b = env[(hop_ - whole - 1) & (kEnvSize - 1)];
        sum += w * (a + (b - a) * frac);
    }
    return sum;
}

const MusicTracker::Output& MusicTracker::process(const std::array<float, kBands>& mag) {
    ++hop_;

    std::array<float, kBands> logMag;
    float flux = 0.f, lowFlux = 0.f, low = 0.f, total = 0.f;
    const auto& before = prevLog_[hop_ & 1]; // two hops back: windows overlap heavily
    for (size_t b = 0; b < kBands; ++b) {
        logMag[b] = std::log1p(400.f * mag[b]);
        float rise = std::max(0.f, logMag[b] - before[b]);
        flux += rise;
        if (b < kLowBands) {
            lowFlux += rise;
            low += mag[b];
        }
        total += mag[b];
        beatSpec_[b] += logMag[b];
    }
    ++beatSpecHops_;
    prevLog_[hop_ & 1] = logMag;
    flux = flux / kBands + lowFlux / kLowBands;

    updateHits(flux);

    // Whiten the envelope so a quiet intro and a loud chorus weigh the same.
    envMean_ += smoothing(0.4f, rate_) * (flux - envMean_);
    float peak = std::max(0.f, flux - envMean_);
    envPower_ += smoothing(4.f, rate_) * (peak * peak - envPower_);
    env_[hop_ & (kEnvSize - 1)] = std::min(peak / std::sqrt(envPower_ + 1e-6f), 6.f);

    lowMean_ += smoothing(0.4f, rate_) * (lowFlux / kLowBands - lowMean_);
    float lowPeak = std::max(0.f, lowFlux / kLowBands - lowMean_);
    lowPower_ += smoothing(4.f, rate_) * (lowPeak * lowPeak - lowPower_);
    phaseEnv_[hop_ & (kEnvSize - 1)] = 0.4f * env_[hop_ & (kEnvSize - 1)] +
                                       2.f * std::min(lowPeak / std::sqrt(lowPower_ + 1e-3f), 6.f);

    lowFluxPeak_ = std::max(lowFlux, lowFluxPeak_ * std::exp(-1.f / (20.f * rate_)));
    lowHit_ = std::max(lowFlux / std::max(lowFluxPeak_, 0.3f), lowHit_ * std::exp(-1.f / (0.06f * rate_)));

    if (hop_ % kTempoInterval == 0 && hop_ > static_cast<uint64_t>(3.f * rate_)) {
        updateTempo();
        if (period_ > 0.0) updatePhase();
    }

    double sinceBeat = static_cast<double>(hop_) - lastBeatHop_;
    if (out_.locked) {
        if (static_cast<double>(hop_) >= nextBeat_) {
            nextBeat_ += period_;
            fireBeat(std::min(1.f, lowHit_ * 1.3f));
        }
    } else {
        // No steady pulse: react to clear single onsets instead.
        float e = env_[hop_ & (kEnvSize - 1)];
        if (e > 2.5f && sinceBeat > 0.28 * rate_) fireBeat(std::min(1.f, e / 5.f));
    }

    updateStructure(logMag, low, total);
    return out_;
}

void MusicTracker::updateTempo() {
    size_t n = static_cast<size_t>(std::min<uint64_t>(hop_, kEnvSize - 1));
    // Autocorrelation of the onset envelope, normalized to lag 0.
    float zero = 1e-6f;
    for (size_t i = 0; i < n; ++i) {
        float e = env_[(hop_ - i) & (kEnvSize - 1)];
        zero += e * e;
    }
    float mean = 0.f;
    for (size_t i = 0; i < n; ++i) mean += env_[(hop_ - i) & (kEnvSize - 1)];
    mean /= static_cast<float>(n);
    zero -= mean * mean * static_cast<float>(n);
    zero = std::max(zero, 1e-6f);
    for (size_t lag = 10; lag < acf_.size(); ++lag) {
        float sum = 0.f;
        if (lag + 8 < n) {
            for (size_t i = 0; i + lag < n; ++i) {
                sum += (env_[(hop_ - i) & (kEnvSize - 1)] - mean) *
                       (env_[(hop_ - i - lag) & (kEnvSize - 1)] - mean);
            }
            sum *= static_cast<float>(n) / static_cast<float>(n - lag);
        }
        acf_[lag] = sum / zero;
    }
    auto acfAt = [this](float lag) {
        size_t i = static_cast<size_t>(lag);
        if (i + 1 >= acf_.size()) return 0.f;
        return acf_[i] + (acf_[i + 1] - acf_[i]) * (lag - static_cast<float>(i));
    };

    // A real tempo also repeats every 2 and 4 beats; the mild preference for
    // ~120 BPM only settles half/double-time ambiguity.
    size_t best = 0;
    for (size_t i = 0; i < tempoScore_.size(); ++i) {
        float bpm = kMinBpm + kBpmStep * static_cast<float>(i);
        float lag = 60.f * rate_ / bpm;
        float octaves = std::log2(bpm / 120.f) / 0.55f;
        float raw = (acfAt(lag) + acfAt(2.f * lag) + acfAt(4.f * lag)) / 3.f;
        float score = std::max(0.f, raw) * std::exp(-0.5f * octaves * octaves);
        tempoScore_[i] += 0.2f * (score - tempoScore_[i]);
        if (tempoScore_[i] > tempoScore_[best]) best = i;
    }
    if (period_ > 0.0) {
        // Stay with the current tempo (refining it) unless another clearly wins.
        int cur = static_cast<int>((60.0 * rate_ / period_ - kMinBpm) / kBpmStep + 0.5);
        int near = std::clamp(cur, 0, static_cast<int>(tempoScore_.size()) - 1);
        for (int i = cur - 6; i <= cur + 6; ++i) {
            if (i >= 0 && i < static_cast<int>(tempoScore_.size()) && tempoScore_[i] > tempoScore_[near]) near = i;
        }
        // Drumless passages are no evidence for a new tempo.
        if (tempoScore_[best] < (out_.breakdown ? 2.5f : 1.25f) * tempoScore_[near]) best = static_cast<size_t>(near);
    }
    float bpm = kMinBpm + kBpmStep * static_cast<float>(best);
    float lag = 60.f * rate_ / bpm;
    // The 4-beat lag pins the period down four times more finely.
    size_t l4 = static_cast<size_t>(4.f * lag + 0.5f);
    size_t top = l4;
    for (size_t l = l4 - 2; l <= l4 + 2 && l + 1 < acf_.size(); ++l) {
        if (acf_[l] > acf_[top]) top = l;
    }
    if (top + 1 < acf_.size()) {
        float a = acf_[top - 1], b = acf_[top], c = acf_[top + 1], d = a - 2.f * b + c;
        float shift = d < -1e-6f ? std::clamp(0.5f * (a - c) / d, -0.5f, 0.5f) : 0.f;
        double refined = (static_cast<double>(top) + shift) / 4.0;
        bool sameTempo = period_ > 0.0 && std::fabs(refined / period_ - 1.0) < 0.04;
        period_ = sameTempo ? period_ + 0.3 * (refined - period_) : refined;
    }

    float raw = (acfAt(lag) + acfAt(2.f * lag) + acfAt(4.f * lag)) / 3.f;
    confidence_ += 0.25f * (std::max(0.f, raw) - confidence_);
    bool wasLocked = out_.locked;
    out_.locked = confidence_ > (wasLocked ? kUnlockConfidence : kLockConfidence);
    if (out_.locked && !wasLocked) {
        nextBeat_ = static_cast<double>(hop_) + period_;
        phaseMisses_ = 100; // snap to the measured phase right away
    }
    out_.bpm = out_.locked ? static_cast<float>(60.0 * rate_ / period_) : 0.f;
}

void MusicTracker::updatePhase() {
    // The kick says which pulse is the beat...
    double kickAge = 0.0;
    float bestSum = -1.f;
    for (double age = 0.0; age < period_; age += 0.5) {
        float sum = combAt(phaseEnv_, age);
        if (sum > bestSum) {
            bestSum = sum;
            kickAge = age;
        }
    }
    // ...and the attack just before it says exactly when: bass energy takes
    // several hops to build up in the FFT window.
    double bestAge = kickAge;
    bestSum = -1.f;
    for (double age = kickAge - 1.0; age < kickAge + 0.2 * period_; age += 0.5) {
        float sum = combAt(env_, std::max(age, 0.0));
        if (sum > bestSum) {
            bestSum = sum;
            bestAge = std::max(age, 0.0);
        }
    }
    double err = static_cast<double>(hop_) - bestAge + period_ - nextBeat_;
    err -= period_ * std::floor(err / period_ + 0.5);
    if (std::fabs(err) < 0.18 * period_) {
        nextBeat_ += 0.35 * err;
        phaseMisses_ = 0;
    } else if (++phaseMisses_ >= 5) {
        nextBeat_ += err;
        phaseMisses_ = 0;
    }
    while (nextBeat_ < lastBeatHop_ + 0.5 * period_) nextBeat_ += period_;
}

// Ears get used to a steady kick; what moves you is what breaks the pattern.
// So an attack only counts as a hit when it beats the level this song has got
// us used to, which follows the hardest attacks quickly and forgets slowly.
void MusicTracker::updateHits(float flux) {
    ++sinceHit_;
    if (flux > 1.18f * hitRef_ && flux > 0.5f && static_cast<float>(sinceHit_) > 0.3f * rate_ &&
        static_cast<float>(hop_) > 4.f * rate_) {
        ++out_.hitCount;
        out_.hitStrength = std::clamp(0.4f + (flux / std::max(hitRef_, 0.1f) - 1.18f), 0.f, 1.f);
        sinceHit_ = 0;
    }
    hitWindow_ = std::max(hitWindow_, flux);
    if (static_cast<float>(++hitHops_) < 0.5f * rate_) return;
    hitRef_ += (hitWindow_ > hitRef_ ? 0.4f : 0.08f) * (hitWindow_ - hitRef_);
    hitWindow_ = 0.f;
    hitHops_ = 0;
}

void MusicTracker::fireBeat(float strength) {
    lastBeatHop_ = static_cast<double>(hop_);
    ++beatIndex_;

    // Downbeat: the position in the bar where bass hits and chord changes pile up.
    float change = 0.f;
    for (size_t b = 0; b < kBands; ++b) {
        beatSpec_[b] /= static_cast<float>(std::max(1, beatSpecHops_));
        change += std::fabs(beatSpec_[b] - prevBeatSpec_[b]);
    }
    // `change` compares the two beats that just ended, so it belongs to the previous one.
    barScore_[static_cast<size_t>(beatIndex_ + 3) % 4] += change / kBands;
    barScore_[static_cast<size_t>(beatIndex_) % 4] += 0.3f * strength;
    for (float& s : barScore_) s *= 0.97f;
    prevBeatSpec_ = beatSpec_;
    beatSpec_.fill(0.f);
    beatSpecHops_ = 0;
    int best = static_cast<int>(std::max_element(barScore_.begin(), barScore_.end()) - barScore_.begin());
    if (barScore_[static_cast<size_t>(best)] > 1.25f * barScore_[static_cast<size_t>(barOffset_)]) barOffset_ = best;

    out_.beatInBar = (beatIndex_ - barOffset_ + 4) % 4;
    if (out_.beatInBar == 0) ++out_.barCount;
    out_.beatStrength = strength;
    ++out_.beatCount;
}

void MusicTracker::updateStructure(const std::array<float, kBands>& logMag, float low, float total) {
    const float dt = 1.f / rate_;
    sinceDrop_ += dt;
    sinceSection_ += dt;

    lowFast_ += smoothing(0.03f, rate_) * (low - lowFast_);
    lowSlow_ += smoothing(0.5f, rate_) * (low - lowSlow_);
    totalSlow_ += smoothing(1.2f, rate_) * (total - totalSlow_);
    // References: the loud passages of the last minute or so.
    lowRef_ += (lowSlow_ > lowRef_ ? smoothing(1.f, rate_) : smoothing(40.f, rate_)) * (lowSlow_ - lowRef_);
    totalRef_ += (totalSlow_ > totalRef_ ? smoothing(1.f, rate_) : smoothing(40.f, rate_)) * (totalSlow_ - totalRef_);
    out_.drive = std::clamp(totalSlow_ / std::max(totalRef_, 1e-4f), 0.f, 1.f);

    float high = 0.f;
    for (size_t b = kHighBand; b < kBands; ++b) high += logMag[b];
    high /= static_cast<float>(kBands - kHighBand);
    highSlow_ += smoothing(0.8f, rate_) * (high - highSlow_);

    bool silent = total < 3e-3f;
    if (silent) {
        silentSeconds_ += dt;
    } else {
        if (silentSeconds_ > 1.f) { // a new track, or play after pause
            ++out_.sectionCount;
            sinceSection_ = 0.f;
            tickCount_ = 0;
        }
        silentSeconds_ = 0.f;
    }

    // Breakdown: bass well below what this song has been doing. Its return,
    // on a real hit, is the drop.
    float lowRel = lowSlow_ / std::max(lowRef_, 1e-4f);
    if (!out_.breakdown) {
        breakSeconds_ = lowRel < 0.3f && !silent ? breakSeconds_ + dt : 0.f;
        if (breakSeconds_ > 1.2f && lowRef_ > 2e-3f) {
            out_.breakdown = true;
            highFloor_ = highSlow_;
        }
        out_.tension = std::max(0.f, out_.tension - 2.f * dt);
    } else {
        breakSeconds_ += dt;
        highFloor_ = std::min(highFloor_, highSlow_);
        // Rising highs without bass: the build-up before the drop.
        float rise = std::clamp((highSlow_ - highFloor_) / std::max(0.5f * highFloor_, 0.15f), 0.f, 1.f);
        out_.tension += smoothing(0.5f, rate_) * (rise - out_.tension);
        if (lowFast_ > 0.6f * lowRef_ && lowHit_ > 0.35f) {
            out_.breakdown = false;
            if (breakSeconds_ > 3.f && sinceDrop_ > 6.f) {
                ++out_.dropCount;
                sinceDrop_ = 0.f;
                sinceSection_ = 0.f;
                tickCount_ = 0; // compare what follows against the new section
                // Drops land on the one: anchor the bar to the nearest beat.
                bool beatJustFired = static_cast<double>(hop_) - lastBeatHop_ < 0.5 * period_;
                int one = beatJustFired ? beatIndex_ : beatIndex_ + 1;
                barOffset_ = one % 4;
                barScore_[static_cast<size_t>(barOffset_)] =
                    1.5f * *std::max_element(barScore_.begin(), barScore_.end()) + 0.5f;
                if (beatJustFired) out_.beatInBar = 0;
            }
            breakSeconds_ = 0.f;
        }
    }

    // Section change: the last half second no longer sounds like the six before it,
    // measured against how much the music normally moves around.
    for (size_t b = 0; b < kBands; ++b) tickAcc_[b] += logMag[b];
    if (static_cast<float>(++tickHops_) < rate_ / kTicksPerSecond) return;
    auto& tick = ticks_[tickCount_ % ticks_.size()];
    for (size_t b = 0; b < kBands; ++b) tick[b] = tickAcc_[b] / static_cast<float>(tickHops_);
    tickAcc_.fill(0.f);
    tickHops_ = 0;
    ++tickCount_;
    if (tickCount_ < ticks_.size() || silent) return;

    float score = 0.f;
    for (size_t b = 0; b < kBands; ++b) {
        float recent = 0.f, ref = 0.f, var = 0.f;
        for (size_t i = 1; i <= kRecentTicks; ++i) recent += ticks_[(tickCount_ - i) % ticks_.size()][b];
        recent /= kRecentTicks;
        for (size_t i = kRecentTicks + 1; i <= ticks_.size(); ++i) ref += ticks_[(tickCount_ - i) % ticks_.size()][b];
        ref /= kReferenceTicks;
        for (size_t i = kRecentTicks + 1; i <= ticks_.size(); ++i) {
            float d = ticks_[(tickCount_ - i) % ticks_.size()][b] - ref;
            var += d * d;
        }
        score += std::fabs(recent - ref) / (std::sqrt(var / kReferenceTicks) + 0.12f);
    }
    score /= kBands;
    if (score > 0.78f && sinceSection_ > 6.f && !out_.breakdown) {
        ++out_.sectionCount;
        sinceSection_ = 0.f;
    }
}

} // namespace geiss4pi
