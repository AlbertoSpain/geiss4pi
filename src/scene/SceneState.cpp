#include "scene/SceneState.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace geiss4pi {

namespace {
float lerp(float a, float b, float t) { return a + (b - a) * t; }
} // namespace

SceneState::SceneState(std::vector<Preset> presets) : presets_(std::move(presets)) {
    if (presets_.empty()) presets_.push_back(Preset{});
    activeIndex_ = 0;
    fromIndex_ = 0;
    transitionT_ = 1.f;
}

void SceneState::selectPreset(int index) {
    if (index < 0 || index >= static_cast<int>(presets_.size())) return;
    if (index == activeIndex_) return;
    fromIndex_ = activeIndex_;
    activeIndex_ = index;
    transitionDur_ = std::max(presets_[activeIndex_].transitionS, 0.01f);
    transitionT_ = 0.f;
}

void SceneState::selectRandomPreset() {
    if (presets_.size() < 2) return;
    int idx;
    do {
        idx = std::rand() % static_cast<int>(presets_.size());
    } while (idx == activeIndex_);
    selectPreset(idx);
}

void SceneState::directorSelectPreset(int index, float transitionS) {
    if (index < 0 || index >= static_cast<int>(presets_.size())) return;
    if (index == activeIndex_) return;
    fromIndex_ = activeIndex_;
    activeIndex_ = index;
    transitionDur_ = std::max(transitionS, 0.01f);
    transitionT_ = 0.f;
}

std::vector<std::string> SceneState::presetNames() const {
    std::vector<std::string> names;
    names.reserve(presets_.size());
    for (const auto& p : presets_) names.push_back(p.name);
    return names;
}

int SceneState::findPresetByName(const std::string& name) const {
    for (size_t i = 0; i < presets_.size(); ++i) {
        if (presets_[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

void SceneState::addZoomOffset(float delta) { zoomOffset_ += delta; }
void SceneState::addRotateOffset(float delta) { rotateOffset_ += delta; }

void SceneState::addFeedbackOffset(float delta) {
    feedbackOffset_ = std::clamp(feedbackOffset_ + delta, -0.2f, 0.2f);
}

void SceneState::accent(float strength) {
    accent_ = std::max(accent_, strength);
    accentFired_ = true;
}

void SceneState::evolve() { paletteShift_ += 0.1f; }

void SceneState::holdPalette(bool hold) {
    directorPalette_ = hold ? params_.paletteIndex : -1;
}

void SceneState::triggerFlash() { flashThisFrame_ = 1.f; }

void SceneState::cyclePalette() {
    int current = paletteOverride_ >= 0 ? paletteOverride_
                                        : paletteIndexFromName(presets_[activeIndex_].palette.name);
    paletteOverride_ = (current + 1) % 5;
}

void SceneState::cycleWaveformMode() {
    int current = waveformOverride_ >= 0
                       ? waveformOverride_
                       : waveformModeIndexFromName(presets_[activeIndex_].waveform.mode);
    waveformOverride_ = (current + 1) % 4;
    // In warp_feedback the wave is what feeds the trails: "none" (3) would leave
    // little more than a black screen, so skip it there.
    int effect = effectOverride_ >= 0 ? effectOverride_ : static_cast<int>(presets_[activeIndex_].effect);
    if (waveformOverride_ == 3 && effect == static_cast<int>(EffectType::WarpFeedback)) waveformOverride_ = 0;
}

void SceneState::cycleEffect() {
    int current = effectOverride_ >= 0 ? effectOverride_ : static_cast<int>(presets_[activeIndex_].effect);
    effectOverride_ = (current + 1) % static_cast<int>(EffectType::Count);
}

void SceneState::cycleMirror() {
    int current = mirrorOverride_ >= 0 ? mirrorOverride_ : static_cast<int>(presets_[activeIndex_].mirror);
    mirrorOverride_ = (current + 1) % static_cast<int>(MirrorMode::Count);
}

void SceneState::addDensityOffset(float delta) {
    // Manual input always wins over any director-set density (see docs/ai-director.md).
    densityDirectorOverride_ = -1.f;
    densityOffset_ = std::clamp(densityOffset_ + delta, -1.f, 1.f);
}

void SceneState::directorSetDensity(float density) {
    // A negative value clears the override (falls back to the active preset's
    // density), used when the director is disabled -- see Director::update().
    densityDirectorOverride_ = density < 0.f ? -1.f : std::clamp(density, 0.f, 1.f);
}

void SceneState::resetOffsets() {
    zoomOffset_ = rotateOffset_ = feedbackOffset_ = densityOffset_ = 0.f;
    densityDirectorOverride_ = -1.f;
    paletteOverride_ = waveformOverride_ = effectOverride_ = mirrorOverride_ = -1;
}

void SceneState::update(float dt, const MusicalState& music) {
    transitionT_ = std::min(transitionT_ + dt / transitionDur_, 1.f);
    const Preset& from = presets_[fromIndex_];
    const Preset& to = presets_[activeIndex_];
    float t = transitionT_;
    float paceTarget = 0.7f + 0.45f * drive_ + 0.7f * tension_;
    moodPace_ += (1.f - std::exp(-dt / 0.6f)) * (paceTarget - moodPace_);
    accent_ *= std::exp(-5.f * dt);
    bass_ += (1.f - std::exp(-dt / 0.2f)) * (music.bass - bass_);
    time_ += dt * pace(); // per-frame equations see time at the scene's pace

    // Beat impulse first: per-frame equations read it as `beat`.
    // Kicked to 1 on beat detection, exponentially decayed otherwise.
    float decay = lerp(from.beat.decay, to.beat.decay, t);
    beatImpulse_ *= std::exp(-decay * dt);
    // The steady beat is a gentle pulse; the big moves are kept for hits that
    // stand out, or a plain kick drum would shake the picture all night.
    if (music.beat) {
        float pulse = 0.25f + 0.2f * music.beatStrength;
        if (music.beatInBar == 0 && music.locked) pulse += 0.08f;
        beatImpulse_ = std::max(beatImpulse_, pulse);
    }
    if (music.hit) beatImpulse_ = std::max(beatImpulse_, 0.65f + 0.35f * music.hitStrength);
    if (accentFired_) beatImpulse_ = 1.f;

    // Per-frame equations (preset schema v4): each side of the transition is
    // evaluated against its own static value (`base`), and the two *results*
    // are lerped -- so crossfades stay continuous even when only one side has
    // an equation for a given parameter.
    ExprContext ctx;
    ctx.time = time_;
    ctx.dt = dt;
    ctx.bass = bass_;
    ctx.mid = music.mid;
    ctx.treb = music.treble;
    ctx.energy = music.energy;
    ctx.beat = beatImpulse_;
    ctx.bpm = music.bpm;
    auto evalSide = [&ctx](const std::shared_ptr<const Expression>& e, float base) {
        if (!e) return base;
        ctx.base = base;
        return e->eval(ctx);
    };
    auto eq = [&](const std::shared_ptr<const Expression>& fromEq, float fromBase,
                  const std::shared_ptr<const Expression>& toEq, float toBase) {
        return lerp(evalSide(fromEq, fromBase), evalSide(toEq, toBase), t);
    };

    float zoom = eq(from.perFrame.zoom, from.warp.zoom, to.perFrame.zoom, to.warp.zoom);
    float rotate = eq(from.perFrame.rotate, from.warp.rotate, to.perFrame.rotate, to.warp.rotate);
    float swirl = eq(from.perFrame.swirl, from.warp.swirl, to.perFrame.swirl, to.warp.swirl);
    float wobble = eq(from.perFrame.wobble, from.warp.wobble, to.perFrame.wobble, to.warp.wobble);
    float wobbleSpeed = lerp(from.warp.wobbleSpeed, to.warp.wobbleSpeed, t);
    float feedback = eq(from.perFrame.feedback, from.feedback, to.perFrame.feedback, to.feedback);
    float amplitude = eq(from.perFrame.waveAmplitude, from.waveform.amplitude,
                         to.perFrame.waveAmplitude, to.waveform.amplitude);
    // The wave reads too flat at screen scale: couple its excursion to the
    // music globally (quiet ~0.5x, loud ~1.4x, extra push on beats) so every
    // preset's wave visibly swells with the music without re-tuning them all.
    // Presets that want a different response can still override via the
    // per-frame wave_amplitude equation.
    amplitude *= 0.5f + 0.9f * music.energy + 0.6f * beatImpulse_;
    float thickness = lerp(from.waveform.thickness, to.waveform.thickness, t);
    float waveScale = lerp(from.waveform.scale, to.waveform.scale, t);
    float brightness = eq(from.perFrame.waveBrightness, from.waveform.brightness,
                          to.perFrame.waveBrightness, to.waveform.brightness);
    float cycleSpeed = eq(from.perFrame.cycleSpeed, from.palette.cycleSpeed,
                          to.perFrame.cycleSpeed, to.palette.cycleSpeed);
    float bassToZoom = lerp(from.audioMod.bassToZoom, to.audioMod.bassToZoom, t);
    float trebleToBrightness = lerp(from.audioMod.trebleToBrightness, to.audioMod.trebleToBrightness, t);

    float zoomKick =
        eq(from.perFrame.beatZoomKick, from.beat.zoomKick, to.perFrame.beatZoomKick, to.beat.zoomKick) *
        beatImpulse_;
    float rotateKick = eq(from.perFrame.beatRotateKick, from.beat.rotateKick,
                          to.perFrame.beatRotateKick, to.beat.rotateKick) *
                       beatImpulse_;
    float flashAmount =
        eq(from.perFrame.beatFlash, from.beat.flash, to.perFrame.beatFlash, to.beat.flash) *
        beatImpulse_;

    float shift = paletteShift_ * (1.f - std::exp(-dt / 0.3f));
    paletteShift_ -= shift;
    paletteCyclePhase_ += cycleSpeed * dt * pace() + shift;

    // Per-frame warp motion, normalized to the 60 fps the presets were tuned
    // at (so a 45 fps Pi and a 120 Hz desktop drift at the same real-time
    // rate) and scaled by the global pace. zoom is a per-frame multiplier, so
    // its *deviation from 1* is what scales.
    // A steady cruise that surges on hits.
    float surge = 0.8f + 1.3f * beatImpulse_ * beatImpulse_;
    float frameScale = dt * 60.f * pace() * surge;
    // Bass speeds up the preset's own drift and beats push outward (zoom < 1).
    // Both used to be *added* to zoom, which sucked the picture into the center
    // on every bass note and left the screen black around it.
    float drift = (zoom + zoomOffset_ - 1.f) * (1.f + 2.f * bassToZoom * bass_);
    drift -= zoomKick + 0.02f * accent_;
    params_.zoom = 1.f + std::clamp(drift, -0.05f, 0.03f) * frameScale;
    params_.rotate = (rotate + rotateOffset_ + rotateKick) * frameScale;
    params_.swirl = swirl * frameScale; // accumulates per frame like rotate (ang += rotate + swirl*r)
    params_.wobble = wobble;
    params_.wobbleSpeed = wobbleSpeed;
    params_.feedback = std::clamp(feedback + feedbackOffset_, 0.0f, 0.995f);
    params_.waveformMode =
        waveformOverride_ >= 0 ? waveformOverride_ : waveformModeIndexFromName(to.waveform.mode);
    params_.waveformAmplitude = amplitude;
    params_.waveformThickness = thickness;
    params_.waveformScale = waveScale;
    params_.waveformBrightness = (brightness + trebleToBrightness * music.treble) * (0.8f + 0.4f * beatImpulse_);
    params_.paletteIndex = paletteOverride_ >= 0   ? paletteOverride_
                           : directorPalette_ >= 0 ? directorPalette_
                                                   : paletteIndexFromName(to.palette.name);
    params_.paletteCyclePhase = paletteCyclePhase_;
    params_.flash = std::clamp(flashAmount + flashThisFrame_ + 0.35f * accent_ * accent_, 0.f, 1.f);
    params_.punch = 0.03f * beatImpulse_ * beatImpulse_ + 0.05f * accent_;
    params_.ambient = lerp(from.ambient, to.ambient, t) * (0.45f + 0.4f * drive_ + 0.55f * beatImpulse_);

    params_.effect = effectOverride_ >= 0 ? effectOverride_ : static_cast<int>(to.effect);
    params_.mirror = mirrorOverride_ >= 0 ? mirrorOverride_ : static_cast<int>(to.mirror);

    float baseDensity = densityDirectorOverride_ >= 0.f
                             ? densityDirectorOverride_
                             : eq(from.perFrame.density, from.density, to.perFrame.density, to.density);
    params_.density = std::clamp(baseDensity + densityOffset_, 0.f, 1.f);

    // Overlays: scalars lerp like everything else; enabled/count switch to
    // the target preset's value as soon as the transition starts (booleans
    // and counts don't interpolate meaningfully).
    params_.burstEnabled = to.overlays.burst.enabled;
    params_.burstCount = to.overlays.burst.count;
    params_.burstSpeed = lerp(from.overlays.burst.speed, to.overlays.burst.speed, t);
    if (accentFired_) {
        params_.burstEnabled = true;
        params_.burstCount = 48;
        params_.burstSpeed = 0.9f;
    }
    params_.chasersEnabled = to.overlays.chasers.enabled;
    params_.chaserCount = to.overlays.chasers.count;
    params_.chaserRadius = lerp(from.overlays.chasers.radius, to.overlays.chasers.radius, t);
    params_.cometsEnabled = to.overlays.comets.enabled;
    params_.cometCount = to.overlays.comets.count;
    params_.cometSpeed = lerp(from.overlays.comets.speed, to.overlays.comets.speed, t);
    params_.gridEnabled = to.overlays.grid.enabled;
    params_.gridSize = to.overlays.grid.size;
    params_.gridIntervalS = lerp(from.overlays.grid.intervalS, to.overlays.grid.intervalS, t);
    params_.starfieldEnabled = to.overlays.starfield.enabled;
    params_.starCount = to.overlays.starfield.count;
    params_.starSpeed = lerp(from.overlays.starfield.speed, to.overlays.starfield.speed, t);

    params_.bass = bass_;
    params_.mid = music.mid;
    params_.treble = music.treble;
    params_.energy = music.energy;
    params_.beatImpulse = beatImpulse_;
    params_.bpm = music.bpm;

    params_.warpDxFrom = from.perVertex.dx;
    params_.warpDyFrom = from.perVertex.dy;
    params_.warpDxTo = to.perVertex.dx;
    params_.warpDyTo = to.perVertex.dy;
    params_.warpEqBlend = t;
    params_.exprTime = time_;
    params_.exprDt = dt;

    flashThisFrame_ = 0.f;
    accentFired_ = false;
}

} // namespace geiss4pi
