#include "audio/AudioOutput.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#if defined(__linux__)
#include <array>
#include <memory>
#endif

namespace geiss4pi {

#if defined(__linux__)

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    return s;
}

// Runs `cmd`, returns its combined stdout, and reports success via `ok`.
std::string runCommand(const std::string& cmd, bool& ok) {
    std::string output;
    std::array<char, 256> buf{};
    FILE* pipe = popen((cmd + " 2>/dev/null").c_str(), "r");
    if (!pipe) {
        ok = false;
        return output;
    }
    while (fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        output += buf.data();
    }
    int rc = pclose(pipe);
    ok = (rc == 0);
    return output;
}

} // namespace

std::vector<std::string> AudioOutput::listSinks() {
    bool ok = false;
    std::string out = runCommand("pactl list short sinks", ok);
    std::vector<std::string> names;
    if (!ok) {
        std::fprintf(stderr, "AudioOutput: 'pactl' not available; cannot list sinks\n");
        return names;
    }
    size_t pos = 0;
    while (pos < out.size()) {
        size_t eol = out.find('\n', pos);
        if (eol == std::string::npos) eol = out.size();
        std::string line = out.substr(pos, eol - pos);
        // Format: "<id>\t<name>\t<module>\t<format>\t<state>"
        size_t tab1 = line.find('\t');
        if (tab1 != std::string::npos) {
            size_t tab2 = line.find('\t', tab1 + 1);
            std::string name = (tab2 == std::string::npos) ? line.substr(tab1 + 1)
                                                             : line.substr(tab1 + 1, tab2 - tab1 - 1);
            if (!name.empty()) names.push_back(name);
        }
        pos = eol + 1;
    }
    return names;
}

std::optional<std::string> AudioOutput::findSinkContaining(const std::string& substr) {
    std::string needle = toLower(substr);
    auto allSinks = listSinks();
    std::fprintf(stderr, "AudioOutput: searching for sink containing '%s' in: ", substr.c_str());
    for (const auto& s : allSinks) std::fprintf(stderr, "[%s] ", s.c_str());
    std::fprintf(stderr, "\n");
    for (const auto& name : allSinks) {
        if (toLower(name).find(needle) != std::string::npos) {
            std::fprintf(stderr, "AudioOutput: found matching sink: '%s'\n", name.c_str());
            return name;
        }
    }
    std::fprintf(stderr, "AudioOutput: no sink found containing '%s'\n", substr.c_str());
    return std::nullopt;
}

bool AudioOutput::setDefaultSink(const std::string& sinkName) {
    bool ok = false;
    runCommand("pactl set-default-sink '" + sinkName + "'", ok);
    if (!ok) {
        std::fprintf(stderr, "AudioOutput: failed to set default sink to '%s'\n", sinkName.c_str());
    }
    return ok;
}

bool AudioOutput::setVolumePercent(int percent) {
    percent = std::clamp(percent, 0, 100);
    // Apply to every sink, not just @DEFAULT_SINK@: in "Both" mode the
    // default is the combine sink, whose volume stacks with each slave's own
    // -- and the Pi's mailbox (jack) sink is known to come up quiet, staying
    // quiet no matter what the combined volume is set to. Unmute as we go.
    bool any = false;
    for (const auto& name : listSinks()) {
        bool ok = false;
        runCommand("pactl set-sink-mute '" + name + "' 0", ok);
        runCommand("pactl set-sink-volume '" + name + "' " + std::to_string(percent) + "%", ok);
        any = any || ok;
    }
    if (!any) std::fprintf(stderr, "AudioOutput: failed to set volume to %d%%\n", percent);
    return any;
}

bool AudioOutput::ensureCombinedSink(const std::string& hdmiSink, const std::string& jackSink,
                                     const std::string& outName) {
    bool ok = false;
    std::string modules = runCommand("pactl list short modules", ok);
    if (ok && modules.find("sink_name=" + outName) != std::string::npos) {
        return true; // already loaded
    }

    std::string cmd = "pactl load-module module-combine-sink sink_name=" + outName + " slaves=" + hdmiSink +
                       "," + jackSink;
    runCommand(cmd, ok);
    if (!ok) {
        std::fprintf(stderr,
                      "AudioOutput: failed to create combined sink '%s' (module-combine-sink may not be "
                      "supported by this pipewire-pulse version)\n",
                      outName.c_str());
    }
    return ok;
}

bool AudioOutput::configureOutput(AudioOutputMode mode) {
    std::fprintf(stderr, "AudioOutput: configuring output mode: %s\n",
                 mode == AudioOutputMode::Hdmi ? "HDMI" : mode == AudioOutputMode::Jack ? "Jack" : "Both");
    auto hdmi = findSinkContaining("hdmi");
    // Jack sink naming varies: older stacks expose "...analog..." /
    // "...headphone...", but a real Pi 3B+ (Raspberry Pi OS, PipeWire 1.4)
    // names it alsa_output.platform-3f00b840.mailbox.stereo-fallback --
    // the headphone jack is driven through the VideoCore mailbox there.
    auto jack = findSinkContaining("analog");
    if (!jack) jack = findSinkContaining("headphone");
    if (!jack) jack = findSinkContaining("mailbox");

    switch (mode) {
        case AudioOutputMode::Hdmi:
            if (!hdmi) {
                std::fprintf(stderr, "AudioOutput: FATAL - no HDMI sink found\n");
                return false;
            }
            std::fprintf(stderr, "AudioOutput: setting default sink to HDMI: %s\n", hdmi->c_str());
            return setDefaultSink(*hdmi);
        case AudioOutputMode::Jack:
            if (!jack) {
                std::fprintf(stderr, "AudioOutput: FATAL - no analog/jack sink found\n");
                return false;
            }
            std::fprintf(stderr, "AudioOutput: setting default sink to Jack: %s\n", jack->c_str());
            return setDefaultSink(*jack);
        case AudioOutputMode::Both:
            if (!hdmi || !jack) {
                std::fprintf(stderr, "AudioOutput: FATAL - need both HDMI and Jack for 'Both' mode (hdmi=%s, jack=%s)\n",
                             hdmi ? hdmi->c_str() : "NOT FOUND", jack ? jack->c_str() : "NOT FOUND");
                return false;
            }
            std::fprintf(stderr, "AudioOutput: creating combined sink from HDMI+Jack\n");
            if (!ensureCombinedSink(*hdmi, *jack)) return false;
            return setDefaultSink("geiss4pi-out");
    }
    return false;
}

#else // !__linux__

std::vector<std::string> AudioOutput::listSinks() { return {}; }
std::optional<std::string> AudioOutput::findSinkContaining(const std::string&) { return std::nullopt; }
bool AudioOutput::setDefaultSink(const std::string&) { return false; }
bool AudioOutput::setVolumePercent(int) { return false; }
bool AudioOutput::ensureCombinedSink(const std::string&, const std::string&, const std::string&) {
    return false;
}
bool AudioOutput::configureOutput(AudioOutputMode) {
    // No-op on non-Linux dev platforms (e.g. macOS) -- output routing is a Pi
    // appliance concern; desktop dev just uses the system default device.
    return false;
}

#endif

} // namespace geiss4pi
