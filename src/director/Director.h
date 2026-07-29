#pragma once

#include "director/LlmDirector.h"
#include "director/MoodClassifier.h"
#include "geiss4pi/Types.h"
#include "scene/SceneState.h"

namespace geiss4pi {

// Level 1 "artistic director" (see docs/ai-director.md): a small, deterministic
// rule engine over MusicalState. Never draws pixels -- only issues preset
// switches/offsets through SceneState, the same surface manual input uses.
// L2 (local classifier) and L3 (remote LLM) plug in at the same seam: they
// only ever bias/override which preset L1 lands on, never render anything.
class Director {
public:
    explicit Director(SceneState& scene);

    void setEnabled(bool enabled) { enabled_ = enabled; }
    bool enabled() const { return enabled_; }

    void setIdleTimeoutSeconds(float seconds) { idleTimeoutSeconds_ = seconds; }

    // Non-owning; caller keeps these alive for the Director's lifetime.
    void setMoodClassifier(MoodClassifier* classifier) { moodClassifier_ = classifier; }
    void setLlmDirector(LlmDirector* llm) { llmDirector_ = llm; }

    void update(float dt, const MusicalState& music);

    const std::string& lastMood() const { return lastMood_.mood; }

private:
    void applySectionChange(const MusicalState& music);

    SceneState& scene_;
    bool enabled_ = true;

    int lastPresetIndex_ = -1;
    float idleTimer_ = 0.f;
    // Anti-monotony window before the director forces a preset change, when
    // no section change fires first. User-tunable from the menu ("Preset
    // Interval", persisted as preset_interval_s in Config).
    float idleTimeoutSeconds_ = 20.f;

    // Section-change detection (novelty spike vs. adaptive threshold), same
    // shape as beat detection in Analyzer -- see docs/ai-director.md#level-1.
    float noveltyAvg_ = 0.f;
    float noveltyVar_ = 0.f;
    float sectionRefractory_ = 5.f; // startup grace period: let novelty stats settle first
    // A detected spike is latched here (seconds of patience left) and lands
    // on the NEXT beat. Requiring spike and beat on the same frame (the old
    // logic) missed most sections on real hardware: the adaptive threshold
    // rises fast enough to swallow the spike before a beat frame arrives.
    float pendingSectionChange_ = 0.f;

    // Level 2: smoothed feature aggregate + periodic mood classification.
    MoodClassifier* moodClassifier_ = nullptr;
    MusicalState aggregate_;
    float moodTimer_ = 0.f;
    MoodEstimate lastMood_{"neutral", 0.f};

    // Level 3: drains directives from a background LLM client, if attached.
    LlmDirector* llmDirector_ = nullptr;
};

} // namespace geiss4pi
