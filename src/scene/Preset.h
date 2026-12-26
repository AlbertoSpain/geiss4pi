#pragma once

#include "geiss4pi/Types.h"
#include "scene/Expression.h"

#include <memory>
#include <string>

namespace geiss4pi {

// Preset JSON schema v4 -- see docs/presets.md for full semantics.
struct Preset {
    std::string name = "Untitled";

    // Which shader family renders this preset (docs/architecture.md#gfx).
    EffectType effect = EffectType::WarpFeedback;

    // Amount of on-screen content (particle count, spectrum bars, band
    // frequency, etc. -- effect-specific). Also the shared lever for the
    // director and the auto perf-fallback (docs/presets.md#density).
    float density = 0.5f;

    // How energetic the scene feels, 0 (calm) .. 1 (wild): the director matches
    // it to the music.
    float intensity = 0.5f;

    // Brightness of the drifting palette-colored glow behind everything, 0..1.
    float ambient = 0.2f;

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
        // Geometry scale toward screen center. < 1 is the original-Geiss wave
        // tunnel: new waves spawn small ("at the far end") and the feedback
        // zoom (< 1) runs the previous ones outward toward the viewer.
        float scale = 1.0f;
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
        // v5 event overlays (docs/presets.md#overlays), the "things keep
        // happening" layer from the original Geiss: objects that spawn,
        // traverse and die, rather than parameters that modulate.
        struct Comets {
            bool enabled = false;
            int count = 3;       // comets in flight at once
            float speed = 0.25f; // cruise speed, clip-units/s
        } comets;
        struct Grid {
            bool enabled = false;
            int size = 24;          // size x size lattice of dots
            float intervalS = 6.0f; // seconds between stamps
        } grid;
        struct Starfield {
            bool enabled = false;
            int count = 90;      // stars in flight
            float speed = 0.5f;  // fly-through speed (depth units/s)
        } starfield;
    } overlays;

    // Per-frame equations (schema v4, docs/presets.md#per-frame), the
    // MilkDrop idea: an equation here is re-evaluated every frame and
    // *replaces* the static value above. Inside an equation `base` is that
    // static value, so "base + 0.01*sin(time*0.1)" modulates instead of
    // replacing. A null entry means "no equation, use the static value".
    struct PerFrame {
        std::shared_ptr<const Expression> zoom;
        std::shared_ptr<const Expression> rotate;
        std::shared_ptr<const Expression> swirl;
        std::shared_ptr<const Expression> wobble;
        std::shared_ptr<const Expression> feedback;
        std::shared_ptr<const Expression> density;
        std::shared_ptr<const Expression> waveAmplitude;
        std::shared_ptr<const Expression> waveBrightness;
        std::shared_ptr<const Expression> cycleSpeed;
        // v4b: beat response. `base` is the static beat.* value; the result
        // is still multiplied by the decaying beat impulse afterwards.
        std::shared_ptr<const Expression> beatFlash;
        std::shared_ptr<const Expression> beatZoomKick;
        std::shared_ptr<const Expression> beatRotateKick;
    } perFrame;

    // Per-vertex warp equations (schema v4c, docs/presets.md#per-vertex),
    // MilkDrop's second pillar: a UV displacement evaluated on the renderer's
    // coarse warp mesh with extra variables x/y/rad/ang, interpolated by the
    // GPU. Only the warp_feedback effect consumes them. `base` is 0 here.
    struct PerVertex {
        std::shared_ptr<const Expression> dx;
        std::shared_ptr<const Expression> dy;
    } perVertex;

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
