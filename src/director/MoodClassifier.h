#pragma once

#include "geiss4pi/Types.h"

#include <string>

namespace geiss4pi {

struct MoodEstimate {
    std::string mood; // "energetic" | "calm" | "dark" | "bright" | "neutral"
    float confidence = 0.f;
};

// Level 2 of the AI director (docs/ai-director.md#level-2): biases the L1 rule
// engine with a genre/mood label. This interface is the integration seam for
// a real on-device model (TensorFlow Lite / ONNX Runtime); see
// HeuristicMoodClassifier for the placeholder shipped today.
class MoodClassifier {
public:
    virtual ~MoodClassifier() = default;
    virtual MoodEstimate classify(const MusicalState& smoothedAggregate) = 0;
};

// Placeholder L2 "classifier": a small rule table over smoothed features
// (energy, bpm, bass/treble balance). Not a trained model -- this exists so
// the Director/SceneState integration seam for L2 is real and testable now;
// swapping in a genuine TFLite/ONNX classifier later only requires a new
// MoodClassifier implementation, no call-site changes (docs/ai-director.md).
class HeuristicMoodClassifier : public MoodClassifier {
public:
    MoodEstimate classify(const MusicalState& s) override {
        if (s.energy > 0.6f && s.bpm > 120.f) return {"energetic", 0.6f};
        if (s.energy < 0.25f) return {"calm", 0.6f};
        if (s.bass > s.treble * 1.5f) return {"dark", 0.5f};
        if (s.treble > s.bass * 1.5f) return {"bright", 0.5f};
        return {"neutral", 0.4f};
    }
};

} // namespace geiss4pi
