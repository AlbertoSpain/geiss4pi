#pragma once

#include <atomic>
#include <cstdint>

namespace geiss4pi {

// Snapshot of the current musical situation, published by the Analyzer once per
// analysis window and consumed by the scene/director layers. Values are smoothed
// and normalized to roughly [0, 1] (see docs/architecture.md).
struct MusicalState {
    float bass = 0.f;
    float mid = 0.f;
    float treble = 0.f;
    float energy = 0.f;
    bool beat = false;
    float bpm = 0.f;
    // Spectral novelty (0..1-ish, unbounded above): how much the spectrum
    // shape just changed vs. its recent baseline. Spikes correlate with
    // section changes (intro->verse->chorus); used by the L1 director for
    // section-synced preset transitions (docs/ai-director.md).
    float novelty = 0.f;
};

// Minimal single-writer/multi-reader seqlock for small POD snapshots. This is a
// simplified seqlock (the copy during a concurrent write is technically a data
// race for non-atomic members) which is an accepted, common simplification for
// plain-float telemetry structs like MusicalState; it is retried until a torn
// read is detected.
template <typename T>
class SeqLock {
public:
    void write(const T& value) {
        uint32_t seq = seq_.load(std::memory_order_relaxed);
        seq_.store(seq + 1, std::memory_order_release); // odd: write in progress
        value_ = value;
        seq_.store(seq + 2, std::memory_order_release); // even: write done
    }

    T read() const {
        T out;
        uint32_t s1, s2;
        do {
            s1 = seq_.load(std::memory_order_acquire);
            while (s1 & 1u) {
                s1 = seq_.load(std::memory_order_acquire);
            }
            out = value_;
            s2 = seq_.load(std::memory_order_acquire);
        } while (s1 != s2);
        return out;
    }

private:
    std::atomic<uint32_t> seq_{0};
    T value_{};
};

// Normalized live-control actions (see docs/controls.md). Keyboard is the initial
// backend; MIDI/gamepad/OSC can map into this same enum later.
enum class ControlAction {
    None,
    SelectPreset1,
    SelectPreset2,
    SelectPreset3,
    SelectPreset4,
    SelectPreset5,
    SelectPreset6,
    SelectPreset7,
    SelectPreset8,
    SelectPreset9,
    SelectPreset10,
    NextPreset, // wraps; reaches presets beyond the 10 digit keys
    PrevPreset,
    RandomPreset,
    ZoomIn,
    ZoomOut,
    RotateLeft,
    RotateRight,
    FeedbackUp,
    FeedbackDown,
    Flash,
    CyclePalette,
    CycleWaveform,
    CycleEffect,
    CycleMirror,
    DensityUp,
    DensityDown,
    ToggleAutoDirector,
    ResetOffsets,
    ToggleHud,
    OpenMenu,
    Quit,
};

// Distinct visual effect "families" (shader techniques), selectable per preset,
// manually, or by the director. Each is a fullscreen-fragment-shader technique
// sharing one common uniform interface (see docs/architecture.md#gfx and
// src/gfx/Shaders.h), so switching effects never changes the render pipeline
// shape -- only which fragment program runs the "effect pass".
enum class EffectType {
    WarpFeedback = 0, // Geiss-style polar warp + feedback trails (the original technique)
    Particles = 1,    // procedural audio-reactive particle field
    Plasma = 2,       // layered procedural noise fields modulated by audio bands
    Tunnel = 3,       // log-polar "infinite tunnel" with scrolling depth bands
    Spectrum = 4,     // FFT bins drawn directly as a radial spectrum
    Count = 5,
};

// Symmetry post-transform applied to the effect's sampling UV before it runs;
// composes with any effect type (docs/presets.md#mirror).
enum class MirrorMode {
    Off = 0,
    Horizontal = 1,
    Kaleidoscope = 2,
    Count = 3,
};


} // namespace geiss4pi
