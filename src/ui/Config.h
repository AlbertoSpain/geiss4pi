#pragma once

#include <string>

namespace geiss4pi {

// Persisted appliance configuration (docs/architecture.md#ui). Stored as JSON
// at a platform-appropriate path; see Config::defaultPath().
struct Config {
    bool firstBootDone = false;
    std::string audioOutput = "both"; // "hdmi" | "jack" | "both" (Linux only)
    int volumePercent = 100;          // software master volume on the default sink (Linux only)
    bool directorEnabled = true;

    // Anti-monotony window (seconds): how long the director lets a preset
    // sit before forcing a change, when no musical section change fires
    // first (menu: "Preset Interval"). 20 by default -- 40 read as too
    // static on the couch.
    int presetIntervalSeconds = 20;

    // Global animation pace multiplier (docs/presets.md#motion-speed): scales
    // every motion source (warp zoom/rotate, shader animation time, overlays,
    // palette cycling) without changing any preset's character. 1.0 = preset
    // design speed; the 0.7 default matches the original Geiss's slower,
    // trance-like drift.
    float motionSpeed = 0.7f;

    // Internal render resolution preset: "low" (1/3 of the display mode),
    // "medium" (1/2), "high" (native, capped at 1080p). Empty = platform
    // default (high on desktop, medium on the Pi). The present pass always
    // upscales with bilinear filtering, so lower settings look softly
    // blurred rather than pixelated -- on the 3B+ prefer lowering this over
    // dropping audio (see image/README.md#troubleshooting). The --quality
    // CLI flag overrides this for one run.
    std::string quality;

    // Frame-rate cap. 0 = platform default: 30 on the Pi, display rate
    // (vsync) on desktop. On the 3B+ the GPU and CPU contend for the shared
    // SDRAM bus, so rendering fewer frames directly frees headroom for the
    // Bluetooth audio path -- capping at 30 roughly halves the render load
    // without touching resolution (image/README.md#troubleshooting).
    int maxFps = 0;

    // Level 3 director (docs/ai-director.md#level-3): disabled by default.
    // Never fatal if misconfigured -- see director/LlmDirector.h.
    bool llmEnabled = false;
    std::string llmEndpoint;
    std::string llmApiKey;

    static std::string defaultPath();
    static Config load(const std::string& path);
    bool save(const std::string& path) const;
};

} // namespace geiss4pi
