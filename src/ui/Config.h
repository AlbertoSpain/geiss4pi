#pragma once

#include <string>

namespace geiss4pi {

// Persisted appliance configuration (docs/architecture.md#ui). Stored as JSON
// at a platform-appropriate path; see Config::defaultPath().
struct Config {
    bool firstBootDone = false;
    std::string audioOutput = "both"; // "hdmi" | "jack" | "both" (Linux only)
    bool directorEnabled = true;

    // Global animation pace multiplier (docs/presets.md#motion-speed): scales
    // every motion source (warp zoom/rotate, shader animation time, overlays,
    // palette cycling) without changing any preset's character. 1.0 = preset
    // design speed; the 0.7 default matches the original Geiss's slower,
    // trance-like drift.
    float motionSpeed = 0.7f;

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
