#include "director/Director.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace geiss4pi {

namespace {
constexpr float kMinDropGap = 4.f;     // seconds between a change and a drop's cut
constexpr float kMinSectionGap = 7.f;  // ... and a section change
constexpr float kMinCalmGap = 1.5f;    // ... and settling into a breakdown (it sets up the drop)
constexpr float kManualHold = 15.f;    // seconds a manual choice is left alone
constexpr int kPhraseBars = 4;         // variation inside a scene
constexpr int kLivelySceneBars = 8;    // "Music" mode: longest scene without an event...
constexpr int kCalmSceneBars = 16;     // ...and in quiet passages
constexpr float kFreeTimeScene = 30.f; // same, when there is no steady beat to count
} // namespace

Director::Director(SceneState& scene) : scene_(scene) {}

// Weighted random pick: presets whose intensity suits the moment (`spread` says
// how strictly) are far more likely, and the last few scenes are out so the set keeps moving.
int Director::pickPreset(float intensity, float spread) const {
    int count = static_cast<int>(scene_.presetCount());
    std::vector<float> weights(static_cast<size_t>(count), 0.f);
    float total = 0.f;
    for (int i = 0; i < count; ++i) {
        bool seen = i == scene_.activePresetIndex() ||
                    (count > 6 && std::find(recent_.begin(), recent_.end(), i) != recent_.end());
        if (seen) continue;
        float d = (scene_.presetIntensity(i) - intensity) / spread;
        weights[static_cast<size_t>(i)] = std::exp(-0.5f * d * d) + 0.005f;
        total += weights[static_cast<size_t>(i)];
    }
    float r = static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX) * total;
    int last = scene_.activePresetIndex();
    for (int i = 0; i < count; ++i) {
        if (weights[static_cast<size_t>(i)] <= 0.f) continue;
        last = i;
        r -= weights[static_cast<size_t>(i)];
        if (r <= 0.f) break;
    }
    return last;
}

void Director::changeScene(bool newColors, float intensity, float spread, float transitionS, const char* reason,
                           const MusicalState& music) {
    if (lastMood_.mood == "energetic") intensity += 0.1f;
    if (lastMood_.mood == "calm") intensity -= 0.1f;
    scene_.holdPalette(!newColors);
    recent_ = {scene_.activePresetIndex(), recent_[0], recent_[1]};
    scene_.directorSelectPreset(pickPreset(std::clamp(intensity, 0.f, 1.f), spread), transitionS);
    lastPresetIndex_ = scene_.activePresetIndex();
    std::printf("[director] %s after %.1fs -> %s (%.0f bpm, drive %.2f)\n", reason, sceneAge_,
                scene_.activePresetName().c_str(), music.bpm, music.drive);
    sceneAge_ = 0.f;
    sceneBars_ = 0;
    pending_ = Pending::None;
}

void Director::update(float dt, const MusicalState& music) {
    int current = scene_.activePresetIndex();
    if (current != lastPresetIndex_) { // changed by hand (or first frame)
        if (lastPresetIndex_ >= 0) manualHold_ = kManualHold;
        lastPresetIndex_ = current;
        scene_.holdPalette(false); // picked by hand: show it as designed
        sceneAge_ = 0.f;
        sceneBars_ = 0;
        pending_ = Pending::None;
    }

    // Drain any Level 3 (remote LLM) directives regardless of enabled_, so a
    // directive that arrives while auto mode is briefly off isn't lost --
    // but only apply it if auto mode is on, keeping manual control authoritative.
    if (llmDirector_) {
        for (const auto& directive : llmDirector_->drainDirectives()) {
            if (!enabled_) continue;
            int idx = scene_.findPresetByName(directive.presetName);
            if (idx < 0) continue;
            scene_.directorSelectPreset(idx, 3.f);
            lastPresetIndex_ = scene_.activePresetIndex();
            sceneAge_ = 0.f;
            sceneBars_ = 0;
        }
    }

    if (!enabled_) {
        scene_.directorSetDensity(-1.f); // release the density override back to the preset default
        scene_.setMood(0.7f, 0.f);
        return;
    }

    sceneAge_ += dt;
    pendingAge_ += dt;
    manualHold_ = std::max(0.f, manualHold_ - dt);
    if (music.bar) ++sceneBars_;

    // Louder passages get more on screen, build-ups wind the motion up. Density
    // follows slowly: it scales shader geometry (rings, cells), which must
    // swell with the song, not jitter with every note.
    density_ += (1.f - std::exp(-dt / 2.5f)) * (0.3f + 0.5f * music.drive - density_);
    scene_.directorSetDensity(density_);
    scene_.setMood(music.drive, music.tension);

    // Level 2: slow feature aggregate + periodic mood classification.
    const float aggAlpha = 0.01f;
    aggregate_.bass += aggAlpha * (music.bass - aggregate_.bass);
    aggregate_.mid += aggAlpha * (music.mid - aggregate_.mid);
    aggregate_.treble += aggAlpha * (music.treble - aggregate_.treble);
    aggregate_.energy += aggAlpha * (music.energy - aggregate_.energy);
    aggregate_.bpm = music.bpm > 0.f ? music.bpm : aggregate_.bpm;
    moodTimer_ += dt;
    if (moodClassifier_ && moodTimer_ > 5.f) {
        moodTimer_ = 0.f;
        lastMood_ = moodClassifier_->classify(aggregate_);
    }

    if (scene_.presetCount() < 2) return;
    const float beatS = music.locked && music.bpm > 0.f ? 60.f / music.bpm : 0.5f;
    const bool free = manualHold_ <= 0.f;

    // The drop: hit it on the spot, hard.
    if (music.drop) {
        scene_.accent(1.f);
        if (free && sceneAge_ > kMinDropGap) {
            changeScene(true, 0.85f, 0.12f, 0.12f, "drop", music);
            // Often heard just ahead of its own downbeat: that one opens the
            // first bar, it doesn't complete one.
            if (music.beatInBar != 0) sceneBars_ = -1;
            return;
        }
    }

    if (music.section && sceneAge_ > kMinSectionGap) {
        pending_ = Pending::Section;
        pendingAge_ = 0.f;
    }
    if (music.breakdown && !wasBreakdown_ && sceneAge_ > kMinCalmGap) {
        pending_ = Pending::Calm;
        pendingAge_ = 0.f;
    }
    wasBreakdown_ = music.breakdown;

    if (free && pending_ == Pending::Calm && (music.beat || pendingAge_ > 1.f)) {
        changeScene(false, 0.2f, 0.12f, 4.f * beatS, "breakdown", music);
        return;
    }
    // A new section starts on a downbeat, and it takes a moment to notice one:
    // if its first bar has only just begun hit the next beat, else wait for the
    // next downbeat.
    if (free && pending_ == Pending::Section &&
        ((music.beat && (!music.locked || music.beatInBar <= 2)) || pendingAge_ > 3.f)) {
        scene_.accent(0.5f);
        changeScene(true, 0.2f + 0.45f * music.drive, 0.25f, 0.5f * beatS, "section", music);
        return;
    }

    if (music.bar && sceneBars_ > 0 && sceneBars_ % kPhraseBars == 0) scene_.evolve();

    // Nothing happened for long enough: move on, still on the bar. Never in a
    // breakdown -- something is about to happen.
    if (!free || music.breakdown) return;
    bool due;
    if (music.locked) {
        bool longEnough = maxSceneSeconds_ > 0.f ? sceneAge_ >= maxSceneSeconds_ : sceneBars_ >= (music.drive > 0.5f ? kLivelySceneBars : kCalmSceneBars);
        due = longEnough && music.bar;
    } else {
        float limit = maxSceneSeconds_ > 0.f ? maxSceneSeconds_ : kFreeTimeScene;
        due = sceneAge_ >= limit && (music.beat || sceneAge_ > limit + 5.f);
    }
    if (due) {
        scene_.accent(0.3f);
        changeScene(false, 0.2f + 0.45f * music.drive, 0.25f, 2.f * beatS, "phrase", music);
    }
}

} // namespace geiss4pi
