#pragma once

#include <string>

namespace geiss4pi {

// Persisted appliance configuration (docs/architecture.md#ui). Stored as JSON
// at a platform-appropriate path; see Config::defaultPath().
struct Config {
    bool firstBootDone = false;
    std::string audioOutput = "both"; // "hdmi" | "jack" | "both" (Linux only)
    bool directorEnabled = true;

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
