#pragma once

#include "geiss4pi/Types.h"

#include <string>

namespace geiss4pi {

// Preset JSON schema v3 -- see docs/presets.md for full semantics.
struct Preset {
    std::string name = "Untitled";

    // Which shader family renders this preset (docs/architecture.md#gfx).
    EffectType effect = EffectType::WarpFeedback;

    // Amount of on-screen content (particle count, spectrum bars, band
    // frequency, etc. -- effect-specific). Also the shared lever for the
    // director and the auto perf-fallback (docs/presets.md#density).
    float density = 0.5f;

    // Symmetry post-transform, composes with any effect (docs/presets.md#mirror).
    MirrorMode mirror = MirrorMode::Off;

    struct Warp {
        float zoom = 0.995f;
        float rotate = 0.003f;
        float swirl = 0.25f;
        float wobble = 0.15f;
        float wobbleSpeed = 0.7f;
    } warp;

    float feedback = 0.97f;

    struct Waveform {
        std::string mode = "line"; // "line" | "circle" | "dots" | "none"
        float amplitude = 0.35f;
        float thickness = 2.0f;
        float brightness = 1.0f;
    } waveform;

    struct Palette {
        std::string name = "fire"; // "fire" | "ocean" | "aurora" | "mono" | "rainbow"
        float cycleSpeed = 0.05f;
    } palette;

    struct Beat {
        float flash = 0.25f;
        float zoomKick = 0.012f;
        float rotateKick = 0.0f;
        float decay = 6.0f;
    } beat;

    struct AudioMod {
        float bassToZoom = 0.0f;
        float trebleToBrightness = 0.0f;
    } audioMod;

    // Composited overlay effects (schema v3, docs/presets.md#overlays), drawn
    // additively into the feedback FBO so the warp smears them into trails.
    struct Overlays {
        struct Burst {
            bool enabled = false;
            int count = 32;      // particles per beat-triggered burst
            float speed = 0.55f; // outward speed, clip-units/s
        } burst;
        struct Chasers {
            bool enabled = false;
            int count = 8;        // dots orbiting the center
            float radius = 0.30f; // orbit radius, clip-units (y axis)
        } chasers;
    } overlays;

    float transitionS = 2.0f;

    static Preset loadFromFile(const std::string& path);
};

int paletteIndexFromName(const std::string& name);
int waveformModeIndexFromName(const std::string& mode);
EffectType effectTypeFromName(const std::string& name);
const char* effectTypeName(EffectType effect);
MirrorMode mirrorModeFromName(const std::string& name);
const char* mirrorModeName(MirrorMode mode);

} // namespace geiss4pi
