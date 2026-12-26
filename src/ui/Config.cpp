#include "ui/Config.h"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace geiss4pi {

namespace fs = std::filesystem;
using json = nlohmann::json;

std::string Config::defaultPath() {
    std::error_code ec;
#if defined(__linux__)
    // The appliance image runs the engine as a dedicated `geiss4pi` user (see
    // docs/image-build.md); prefer the system path if it's writable, else fall
    // back to the user's own config dir (handy for a manual/dev install).
    const fs::path systemPath = "/var/lib/geiss4pi/config.json";
    if (fs::exists(systemPath.parent_path(), ec) || fs::create_directories(systemPath.parent_path(), ec)) {
        std::ofstream test(systemPath, std::ios::app);
        if (test.good()) return systemPath.string();
    }
#endif
    const char* home = std::getenv("HOME");
    fs::path base = home ? fs::path(home) / ".config" / "geiss4pi" : fs::path(".geiss4pi");
    fs::create_directories(base, ec);
    return (base / "config.json").string();
}

Config Config::load(const std::string& path) {
    Config cfg;
    std::ifstream f(path);
    if (!f) return cfg; // no config yet -- defaults (and first-boot tutorial) apply

    try {
        json j;
        f >> j;
        if (j.contains("first_boot_done")) cfg.firstBootDone = j.at("first_boot_done").get<bool>();
        if (j.contains("audio_output")) cfg.audioOutput = j.at("audio_output").get<std::string>();
        if (j.contains("volume_percent")) cfg.volumePercent = j.at("volume_percent").get<int>();
        if (j.contains("director_enabled")) cfg.directorEnabled = j.at("director_enabled").get<bool>();
        if (j.contains("max_scene_s")) cfg.maxSceneSeconds = j.at("max_scene_s").get<int>();
        if (j.contains("motion_speed")) cfg.motionSpeed = j.at("motion_speed").get<float>();
        if (j.contains("brightness_percent")) cfg.brightnessPercent = j.at("brightness_percent").get<int>();
        if (j.contains("quality")) cfg.quality = j.at("quality").get<std::string>();
        if (j.contains("max_fps")) cfg.maxFps = j.at("max_fps").get<int>();
        if (j.contains("llm_enabled")) cfg.llmEnabled = j.at("llm_enabled").get<bool>();
        if (j.contains("llm_endpoint")) cfg.llmEndpoint = j.at("llm_endpoint").get<std::string>();
        if (j.contains("llm_api_key")) cfg.llmApiKey = j.at("llm_api_key").get<std::string>();
    } catch (const std::exception&) {
        // Corrupt/unreadable config: fall back to defaults rather than crash.
    }
    return cfg;
}

bool Config::save(const std::string& path) const {
    json j;
    j["first_boot_done"] = firstBootDone;
    j["audio_output"] = audioOutput;
    j["volume_percent"] = volumePercent;
    j["director_enabled"] = directorEnabled;
    j["max_scene_s"] = maxSceneSeconds;
    j["motion_speed"] = motionSpeed;
    j["brightness_percent"] = brightnessPercent;
    j["quality"] = quality;
    j["max_fps"] = maxFps;
    j["llm_enabled"] = llmEnabled;
    j["llm_endpoint"] = llmEndpoint;
    j["llm_api_key"] = llmApiKey;

    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    f << j.dump(2);
    return f.good();
}

} // namespace geiss4pi
