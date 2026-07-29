#pragma once

#include <optional>
#include <string>
#include <vector>

namespace geiss4pi {

// Selects where audio comes out on the appliance: HDMI, the 3.5mm jack, or
// both simultaneously (docs/vision.md, docs/image-build.md#audio-routing-model).
// Implemented by shelling out to `pactl` (the PulseAudio-compatible CLI that
// pipewire-pulse provides) rather than linking the PipeWire C API directly --
// simpler and this is exactly how the on-screen menu (Phase 4) and first-boot
// provisioning are expected to configure output. Linux-only: a no-op stub is
// compiled on other platforms (e.g. macOS dev) so callers don't need `#ifdef`s.
enum class AudioOutputMode {
    Hdmi,
    Jack,
    Both,
};

class AudioOutput {
public:
    // Best-effort sink discovery: returns the first sink name whose PipeWire
    // node name contains `substr` (case-insensitive), e.g. "hdmi" or "analog".
    // Sink naming varies by kernel/driver revision, so this is a heuristic --
    // verify actual names on real hardware with `pactl list short sinks` and
    // adjust the substrings passed in if needed.
    static std::optional<std::string> findSinkContaining(const std::string& substr);
    static std::vector<std::string> listSinks();

    static bool setDefaultSink(const std::string& sinkName);

    // Software master volume, 0-100, applied to @DEFAULT_SINK@ (sinks start
    // at 100%; the effective playback level is this times whatever the
    // phone's AVRCP volume sends). Re-apply after configureOutput(): volume
    // is per-sink, so switching the default sink would otherwise revert it.
    static bool setVolumePercent(int percent);

    // Idempotent: creates (if missing) a PipeWire combine-sink named
    // `outName` spanning `hdmiSink` and `jackSink`, via pipewire-pulse's
    // module-combine-sink support.
    static bool ensureCombinedSink(const std::string& hdmiSink, const std::string& jackSink,
                                    const std::string& outName = "geiss4pi-out");

    // High-level entry point: resolves HDMI/jack sink names heuristically and
    // configures the requested output mode. Returns false (logs a warning) if
    // sinks can't be found or `pactl` isn't available -- never fatal, since
    // audio still plays out of whatever the system default already is.
    static bool configureOutput(AudioOutputMode mode);
};

} // namespace geiss4pi
