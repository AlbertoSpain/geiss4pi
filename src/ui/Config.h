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

    // Longest a scene may last when nothing happens in the music (menu: "Scene
    // Change"), in seconds; 0 = let the music decide. The key replaces
    // `preset_interval_s`, deliberately not migrated: that one was the plain
    // timer that used to drive most changes.
    int maxSceneSeconds = 0;

    // Global animation pace multiplier (docs/presets.md#motion-speed): scales
    // every motion source (warp zoom/rotate, shader animation time, overlays,
    // palette cycling) without changing any preset's character. 1.0 = preset
    // design speed; the 0.7 default matches the original Geiss's slower,
    // trance-like drift.
    float motionSpeed = 0.7f;

    // Picture brightness in percent (menu: "Brightness"); 100 = as designed.
    int brightnessPercent = 100;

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
