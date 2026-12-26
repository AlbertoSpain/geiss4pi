#pragma once

#include "director/LlmDirector.h"
#include "director/MoodClassifier.h"
#include "geiss4pi/Types.h"
#include "scene/SceneState.h"

#include <array>

namespace geiss4pi {

// Level 1 "artistic director" (see docs/ai-director.md): a small rule engine
// that turns musical events into scene changes. Never draws pixels -- only
// goes through SceneState, the same surface manual input uses. L2 (local
// classifier) and L3 (remote LLM) plug in at the same seam: they only ever
// bias/override which preset L1 lands on.
class Director {
public:
    explicit Director(SceneState& scene);

    void setEnabled(bool enabled) { enabled_ = enabled; }
    bool enabled() const { return enabled_; }

    // Longest a scene may last when the music gives no reason to change;
    // 0 = decide by the music alone (8-16 bars). Always lands on a downbeat.
    void setMaxSceneSeconds(float seconds) { maxSceneSeconds_ = seconds; }

    // Non-owning; caller keeps these alive for the Director's lifetime.
    void setMoodClassifier(MoodClassifier* classifier) { moodClassifier_ = classifier; }
    void setLlmDirector(LlmDirector* llm) { llmDirector_ = llm; }

    void update(float dt, const MusicalState& music);

    const std::string& lastMood() const { return lastMood_.mood; }

private:
    // newColors: take the new preset's palette instead of carrying the current one.
    void changeScene(bool newColors, float intensity, float spread, float transitionS, const char* reason,
                     const MusicalState& music);
    int pickPreset(float intensity, float spread) const;

    SceneState& scene_;
    bool enabled_ = true;
    float maxSceneSeconds_ = 0.f;

    int lastPresetIndex_ = -1;
    float sceneAge_ = 0.f;
    int sceneBars_ = 0;
    float manualHold_ = 0.f; // leave a scene the user picked alone for a while
    float density_ = 0.5f;
    std::array<int, 3> recent_{-1, -1, -1}; // don't come straight back

    // A change that is due but waits for its musical moment.
    enum class Pending { None, Section, Calm } pending_ = Pending::None;
    float pendingAge_ = 0.f;
    bool wasBreakdown_ = false;

    // Level 2: smoothed feature aggregate + periodic mood classification.
    MoodClassifier* moodClassifier_ = nullptr;
    MusicalState aggregate_;
    float moodTimer_ = 0.f;
    MoodEstimate lastMood_{"neutral", 0.f};

    // Level 3: drains directives from a background LLM client, if attached.
    LlmDirector* llmDirector_ = nullptr;
};

} // namespace geiss4pi
