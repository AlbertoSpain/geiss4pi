#include "director/Director.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace geiss4pi {

Director::Director(SceneState& scene) : scene_(scene) {}

void Director::applySectionChange(const MusicalState&) {
    // Level 2 bias: prefer a preset whose name hints at the classified mood,
    // among the presets that aren't already active. Falls back to a plain
    // random pick if nothing matches or no classifier is attached -- this is
    // a heuristic seam, not a real recommender (docs/ai-director.md#level-2).
    static const std::pair<const char*, const char*> kMoodHints[] = {
        {"energetic", "Vortex"}, {"energetic", "Photon"}, {"energetic", "Strobe"},
        {"calm", "Liquid"},      {"calm", "Plasma"},
        {"dark", "Tunnel"},      {"dark", "Warp"},
        {"bright", "Nebula"},    {"bright", "Analyzer"},
    };

    std::vector<std::string> names = scene_.presetNames();
    std::vector<int> candidates;
    if (moodClassifier_) {
        for (const auto& hint : kMoodHints) {
            if (lastMood_.mood != hint.first) continue;
            for (size_t i = 0; i < names.size(); ++i) {
                if (static_cast<int>(i) != scene_.activePresetIndex() && names[i].find(hint.second) != std::string::npos) {
                    candidates.push_back(static_cast<int>(i));
                }
            }
        }
    }

    if (!candidates.empty()) {
        int pick = candidates[static_cast<size_t>(std::rand()) % candidates.size()];
        scene_.directorSelectPreset(pick, 3.f);
    } else {
        scene_.selectRandomPreset();
    }
}

void Director::update(float dt, const MusicalState& music) {
    // Track preset changes from *any* source (manual or director) to reset the
    // anti-monotony timer -- a keypress counts as "something happened" too.
    int current = scene_.activePresetIndex();
    if (current != lastPresetIndex_) {
        idleTimer_ = 0.f;
        lastPresetIndex_ = current;
    }

    // Drain any Level 3 (remote LLM) directives regardless of enabled_, so a
    // directive that arrives while auto mode is briefly off isn't lost --
    // but only apply it if auto mode is on, keeping manual control authoritative.
    if (llmDirector_) {
        for (const auto& directive : llmDirector_->drainDirectives()) {
            if (!enabled_) continue;
            int idx = scene_.findPresetByName(directive.presetName);
            if (idx >= 0) scene_.directorSelectPreset(idx, 3.f);
        }
    }

    if (!enabled_) {
        scene_.directorSetDensity(-1.f); // release the density override back to the preset default
        return;
    }

    idleTimer_ += dt;
    sectionRefractory_ = std::max(0.f, sectionRefractory_ - dt);

    // Energy mapping (docs/ai-director.md#level-1): louder passages get more
    // on-screen density; quieter passages settle down. This composes with any
    // manual density offset in SceneState -- manual input still wins.
    scene_.directorSetDensity(std::clamp(0.25f + music.energy * 0.6f, 0.f, 1.f));

    // Level 2: slow feature aggregate + periodic mood classification.
    const float aggAlpha = 0.01f;
    aggregate_.bass = (1.f - aggAlpha) * aggregate_.bass + aggAlpha * music.bass;
    aggregate_.mid = (1.f - aggAlpha) * aggregate_.mid + aggAlpha * music.mid;
    aggregate_.treble = (1.f - aggAlpha) * aggregate_.treble + aggAlpha * music.treble;
    aggregate_.energy = (1.f - aggAlpha) * aggregate_.energy + aggAlpha * music.energy;
    aggregate_.bpm = music.bpm > 0.f ? music.bpm : aggregate_.bpm;
    moodTimer_ += dt;
    if (moodClassifier_ && moodTimer_ > 5.f) {
        moodTimer_ = 0.f;
        lastMood_ = moodClassifier_->classify(aggregate_);
    }

    // Section-change detection: novelty spike vs. an adaptive threshold, same
    // shape as Analyzer's beat detector. On a genuine section change, land a
    // preset switch on the next beat rather than mid-phrase. Tuned down
    // (2.5 sigma / 0.03 floor -> 2.0 / 0.015) after on-device observation:
    // transitions almost always came from the idle timer, i.e. real section
    // changes were sailing under the old threshold.
    const float alpha = 0.03f;
    noveltyAvg_ = (1.f - alpha) * noveltyAvg_ + alpha * music.novelty;
    float diff = music.novelty - noveltyAvg_;
    noveltyVar_ = (1.f - alpha) * noveltyVar_ + alpha * diff * diff;
    float threshold = noveltyAvg_ + 2.f * std::sqrt(std::max(noveltyVar_, 1e-6f));

    // Latch the spike and wait (briefly) for a beat instead of requiring both
    // on the same frame -- see pendingSectionChange_ in Director.h.
    if (music.novelty > threshold && music.novelty > 0.015f && sectionRefractory_ <= 0.f) {
        pendingSectionChange_ = 2.f;
    } else {
        pendingSectionChange_ = std::max(0.f, pendingSectionChange_ - dt);
    }
    if (pendingSectionChange_ > 0.f && music.beat && scene_.presetCount() > 1) {
        applySectionChange(music);
        sectionRefractory_ = 20.f; // don't re-trigger for a while, even on a residual false positive
        pendingSectionChange_ = 0.f;
        idleTimer_ = 0.f;
        return;
    }

    // Anti-monotony (L1 v0): if nothing has changed the scene for a while,
    // land a soft transition on the next beat.
    if (idleTimer_ > idleTimeoutSeconds_ && music.beat) {
        applySectionChange(music);
        idleTimer_ = 0.f;
    }
}

} // namespace geiss4pi
