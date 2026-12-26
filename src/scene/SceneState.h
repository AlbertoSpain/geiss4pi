#pragma once

#include "geiss4pi/Types.h"
#include "scene/Preset.h"

#include <algorithm>
#include <string>
#include <vector>

namespace geiss4pi {

// Final, per-frame parameters consumed by the renderer. Produced by SceneState::update().
struct RenderParams {
    int effect = 0;   // EffectType
    int mirror = 0;   // MirrorMode
    float density = 0.5f;

    float zoom = 1.f;
    float rotate = 0.f;
    float swirl = 0.f;
    float wobble = 0.f;
    float wobbleSpeed = 0.f;
    float feedback = 0.97f;
    int waveformMode = 0;
    float waveformAmplitude = 0.35f;
    float waveformThickness = 2.f;
    float waveformBrightness = 1.f;
    float waveformScale = 1.f; // geometry scale toward center (wave-tunnel look when < 1)
    int paletteIndex = 0;
    float paletteCyclePhase = 0.f;
    float flash = 0.f; // additive white flash for this frame only, 0..1

    // Overlay layer (Geiss-style composited effects, preset schema v3):
    // beat-triggered radial bursts and orbiting chaser dots, drawn additively
    // into the feedback FBO so the warp smears them into trails
    // (docs/presets.md#overlays).
    bool burstEnabled = false;
    int burstCount = 32;
    float burstSpeed = 0.55f;
    bool chasersEnabled = false;
    int chaserCount = 8;
    float chaserRadius = 0.30f;
    // v5 event overlays: comets crossing the screen, dot-grid stamps that the
    // warp dissolves like smoke, and a perspective starfield fly-through.
    bool cometsEnabled = false;
    int cometCount = 3;
    float cometSpeed = 0.25f;
    bool gridEnabled = false;
    int gridSize = 24;
    float gridIntervalS = 6.f;
    bool starfieldEnabled = false;
    int starCount = 90;
    float starSpeed = 0.5f;

    // Raw musical features, forwarded so effect shaders can react directly
    // (docs/architecture.md#gfx).
    float bass = 0.f;
    float mid = 0.f;
    float treble = 0.f;
    float energy = 0.f;
    float beatImpulse = 0.f;
    float punch = 0.f;   // whole-picture zoom at present time, 0.02 = 2%
    float ambient = 0.f; // brightness of the drifting background glow
    float bpm = 0.f; // drives chaser orbit speed

    // Per-vertex warp equations (preset schema v4c): evaluated by the
    // renderer on its coarse warp mesh, from/to sides blended by
    // warpEqBlend for transition continuity. All null when neither active
    // preset has them (the renderer then skips the mesh path entirely).
    std::shared_ptr<const Expression> warpDxFrom, warpDyFrom;
    std::shared_ptr<const Expression> warpDxTo, warpDyTo;
    float warpEqBlend = 1.f; // transition progress, 0 = from, 1 = to
    float exprTime = 0.f;    // equation clock (Motion Speed-scaled)
    float exprDt = 0.f;
};

// The live scene: active/target preset with interpolated transitions, plus the
// keyboard "offset layer" (docs/presets.md#live-overrides) that composes with
// preset values and director directives. Manual input always wins.
class SceneState {
public:
    explicit SceneState(std::vector<Preset> presets);

    void selectPreset(int index); // 0-based
    void selectRandomPreset();

    // Live keyboard offsets.
    void addZoomOffset(float delta);
    void addRotateOffset(float delta);
    void addFeedbackOffset(float delta);
    void triggerFlash();
    void cyclePalette();
    void cycleWaveformMode();
    void cycleEffect();
    void cycleMirror();
    void addDensityOffset(float delta);
    void resetOffsets();

    // Director-facing (L1/L2/L3): schedule a preset switch with a given transition time.
    void directorSelectPreset(int index, float transitionS);
    void directorSetDensity(float density);
    // How the song feels right now (both 0..1): sets the overall motion speed.
    void setMood(float drive, float tension) {
        drive_ = drive;
        tension_ = tension;
    }
    // Keep the next preset in the current colors, so consecutive scenes read as
    // one journey; released by the next change without it.
    void holdPalette(bool hold);
    // One-off hit for a drop or a new section: flash, picture punch, burst.
    void accent(float strength);
    // Small shift along the palette at a phrase boundary.
    void evolve();

    // Global animation pace (Config::motionSpeed): scales per-frame warp
    // motion here; the render loop scales the shader animation clock by the
    // same factor so every motion source slows coherently.
    void setPace(float pace) { pace_ = std::clamp(pace, 0.1f, 2.f); }
    float pace() const { return pace_ * moodPace_; }

    void update(float dt, const MusicalState& music);

    const RenderParams& renderParams() const { return params_; }
    int activePresetIndex() const { return activeIndex_; }
    const std::string& activePresetName() const { return presets_[activeIndex_].name; }
    size_t presetCount() const { return presets_.size(); }
    std::vector<std::string> presetNames() const;
    // Any live keyboard change still in effect (R clears them).
    bool hasOverrides() const {
        return zoomOffset_ != 0.f || rotateOffset_ != 0.f || feedbackOffset_ != 0.f || densityOffset_ != 0.f ||
               paletteOverride_ >= 0 || waveformOverride_ >= 0 || effectOverride_ >= 0 || mirrorOverride_ >= 0;
    }
    float presetIntensity(int index) const { return presets_[static_cast<size_t>(index)].intensity; }
    int findPresetByName(const std::string& name) const;

private:
    std::vector<Preset> presets_;
    int activeIndex_ = 0;
    int fromIndex_ = 0;
    float transitionT_ = 1.f; // 0..1 progress
    float transitionDur_ = 1.f;

    float zoomOffset_ = 0.f;
    float rotateOffset_ = 0.f;
    float feedbackOffset_ = 0.f;
    float densityOffset_ = 0.f;
    int paletteOverride_ = -1;   // -1 = use active preset's palette
    int waveformOverride_ = -1;  // -1 = use active preset's waveform mode
    int effectOverride_ = -1;    // -1 = use active preset's effect
    int mirrorOverride_ = -1;    // -1 = use active preset's mirror mode
    float densityDirectorOverride_ = -1.f; // -1 = no director override active

    float beatImpulse_ = 0.f;
    float time_ = 0.f; // `time` variable for per-frame equations, pace-scaled
    float flashThisFrame_ = 0.f;
    float paletteCyclePhase_ = 0.f;
    float pace_ = 1.f;

    float drive_ = 0.7f, tension_ = 0.f;
    float moodPace_ = 1.f;
    float accent_ = 0.f; // decaying hit
    bool accentFired_ = false;
    float bass_ = 0.f;          // smoothed: the raw band jumps on every kick
    int directorPalette_ = -1;  // palette carried over between scenes
    float paletteShift_ = 0.f;            // palette distance still to travel

    RenderParams params_{};
};

} // namespace geiss4pi
