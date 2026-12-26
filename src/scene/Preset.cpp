#include "scene/Preset.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace geiss4pi {

using json = nlohmann::json;

namespace {
template <typename T>
T getOr(const json& j, const char* key, T def) {
    if (j.contains(key)) return j.at(key).get<T>();
    return def;
}
} // namespace

Preset Preset::loadFromFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error("cannot open preset file: " + path);

    json j;
    f >> j;

    Preset p;
    p.name = getOr<std::string>(j, "name", p.name);
    p.effect = effectTypeFromName(getOr<std::string>(j, "effect", std::string(effectTypeName(p.effect))));
    p.density = getOr(j, "density", p.density);
    p.intensity = getOr(j, "intensity", p.intensity);
    p.ambient = getOr(j, "ambient", p.ambient);
    p.mirror = mirrorModeFromName(getOr<std::string>(j, "mirror", std::string(mirrorModeName(p.mirror))));

    if (j.contains("warp")) {
        const auto& w = j.at("warp");
        p.warp.zoom = getOr(w, "zoom", p.warp.zoom);
        p.warp.rotate = getOr(w, "rotate", p.warp.rotate);
        p.warp.swirl = getOr(w, "swirl", p.warp.swirl);
        p.warp.wobble = getOr(w, "wobble", p.warp.wobble);
        p.warp.wobbleSpeed = getOr(w, "wobble_speed", p.warp.wobbleSpeed);
    }

    p.feedback = getOr(j, "feedback", p.feedback);

    if (j.contains("waveform")) {
        const auto& wv = j.at("waveform");
        p.waveform.mode = getOr<std::string>(wv, "mode", p.waveform.mode);
        p.waveform.amplitude = getOr(wv, "amplitude", p.waveform.amplitude);
        p.waveform.thickness = getOr(wv, "thickness", p.waveform.thickness);
        p.waveform.brightness = getOr(wv, "brightness", p.waveform.brightness);
        p.waveform.scale = getOr(wv, "scale", p.waveform.scale);
    }

    if (j.contains("palette")) {
        const auto& pal = j.at("palette");
        p.palette.name = getOr<std::string>(pal, "name", p.palette.name);
        p.palette.cycleSpeed = getOr(pal, "cycle_speed", p.palette.cycleSpeed);
    }

    if (j.contains("beat")) {
        const auto& b = j.at("beat");
        p.beat.flash = getOr(b, "flash", p.beat.flash);
        p.beat.zoomKick = getOr(b, "zoom_kick", p.beat.zoomKick);
        p.beat.rotateKick = getOr(b, "rotate_kick", p.beat.rotateKick);
        p.beat.decay = getOr(b, "decay", p.beat.decay);
    }

    if (j.contains("audio_mod")) {
        const auto& am = j.at("audio_mod");
        p.audioMod.bassToZoom = getOr(am, "bass_to_zoom", p.audioMod.bassToZoom);
        p.audioMod.trebleToBrightness = getOr(am, "treble_to_brightness", p.audioMod.trebleToBrightness);
    }

    if (j.contains("overlays")) {
        const auto& ov = j.at("overlays");
        if (ov.contains("burst")) {
            const auto& b = ov.at("burst");
            p.overlays.burst.enabled = getOr(b, "enabled", p.overlays.burst.enabled);
            p.overlays.burst.count = getOr(b, "count", p.overlays.burst.count);
            p.overlays.burst.speed = getOr(b, "speed", p.overlays.burst.speed);
        }
        if (ov.contains("chasers")) {
            const auto& c = ov.at("chasers");
            p.overlays.chasers.enabled = getOr(c, "enabled", p.overlays.chasers.enabled);
            p.overlays.chasers.count = getOr(c, "count", p.overlays.chasers.count);
            p.overlays.chasers.radius = getOr(c, "radius", p.overlays.chasers.radius);
        }
        if (ov.contains("comets")) {
            const auto& c = ov.at("comets");
            p.overlays.comets.enabled = getOr(c, "enabled", p.overlays.comets.enabled);
            p.overlays.comets.count = getOr(c, "count", p.overlays.comets.count);
            p.overlays.comets.speed = getOr(c, "speed", p.overlays.comets.speed);
        }
        if (ov.contains("grid")) {
            const auto& g = ov.at("grid");
            p.overlays.grid.enabled = getOr(g, "enabled", p.overlays.grid.enabled);
            p.overlays.grid.size = getOr(g, "size", p.overlays.grid.size);
            p.overlays.grid.intervalS = getOr(g, "interval_s", p.overlays.grid.intervalS);
        }
        if (ov.contains("starfield")) {
            const auto& s = ov.at("starfield");
            p.overlays.starfield.enabled = getOr(s, "enabled", p.overlays.starfield.enabled);
            p.overlays.starfield.count = getOr(s, "count", p.overlays.starfield.count);
            p.overlays.starfield.speed = getOr(s, "speed", p.overlays.starfield.speed);
        }
    }

    if (j.contains("per_frame")) {
        const auto& pf = j.at("per_frame");
        auto compileEq = [&](const char* key) -> std::shared_ptr<const Expression> {
            if (!pf.contains(key)) return nullptr;
            std::string err;
            auto e = Expression::compile(pf.at(key).get<std::string>(), &err);
            // A bad equation degrades to the static value instead of failing
            // the whole preset load.
            if (!e) {
                std::fprintf(stderr, "preset '%s': ignoring per_frame.%s: %s\n", p.name.c_str(),
                             key, err.c_str());
            }
            return e;
        };
        p.perFrame.zoom = compileEq("zoom");
        p.perFrame.rotate = compileEq("rotate");
        p.perFrame.swirl = compileEq("swirl");
        p.perFrame.wobble = compileEq("wobble");
        p.perFrame.feedback = compileEq("feedback");
        p.perFrame.density = compileEq("density");
        p.perFrame.waveAmplitude = compileEq("wave_amplitude");
        p.perFrame.waveBrightness = compileEq("wave_brightness");
        p.perFrame.cycleSpeed = compileEq("cycle_speed");
        p.perFrame.beatFlash = compileEq("flash");
        p.perFrame.beatZoomKick = compileEq("zoom_kick");
        p.perFrame.beatRotateKick = compileEq("rotate_kick");
    }

    if (j.contains("per_vertex")) {
        const auto& pv = j.at("per_vertex");
        auto compileEq = [&](const char* key) -> std::shared_ptr<const Expression> {
            if (!pv.contains(key)) return nullptr;
            std::string err;
            auto e = Expression::compile(pv.at(key).get<std::string>(), &err);
            if (!e) {
                std::fprintf(stderr, "preset '%s': ignoring per_vertex.%s: %s\n", p.name.c_str(),
                             key, err.c_str());
            }
            return e;
        };
        p.perVertex.dx = compileEq("dx");
        p.perVertex.dy = compileEq("dy");
    }

    p.transitionS = getOr(j, "transition_s", p.transitionS);

    return p;
}

int paletteIndexFromName(const std::string& name) {
    if (name == "fire") return 0;
    if (name == "ocean") return 1;
    if (name == "aurora") return 2;
    if (name == "mono") return 3;
    if (name == "rainbow") return 4;
    return 0;
}

int waveformModeIndexFromName(const std::string& mode) {
    if (mode == "line") return 0;
    if (mode == "circle") return 1;
    if (mode == "dots") return 2;
    if (mode == "none") return 3;
    return 0;
}

EffectType effectTypeFromName(const std::string& name) {
    if (name == "warp_feedback") return EffectType::WarpFeedback;
    if (name == "particles") return EffectType::Particles;
    if (name == "plasma") return EffectType::Plasma;
    if (name == "tunnel") return EffectType::Tunnel;
    if (name == "spectrum") return EffectType::Spectrum;
    return EffectType::WarpFeedback;
}

const char* effectTypeName(EffectType effect) {
    switch (effect) {
        case EffectType::WarpFeedback: return "warp_feedback";
        case EffectType::Particles: return "particles";
        case EffectType::Plasma: return "plasma";
        case EffectType::Tunnel: return "tunnel";
        case EffectType::Spectrum: return "spectrum";
        default: return "warp_feedback";
    }
}

MirrorMode mirrorModeFromName(const std::string& name) {
    if (name == "off") return MirrorMode::Off;
    if (name == "horizontal") return MirrorMode::Horizontal;
    if (name == "kaleidoscope") return MirrorMode::Kaleidoscope;
    return MirrorMode::Off;
}

const char* mirrorModeName(MirrorMode mode) {
    switch (mode) {
        case MirrorMode::Off: return "off";
        case MirrorMode::Horizontal: return "horizontal";
        case MirrorMode::Kaleidoscope: return "kaleidoscope";
        default: return "off";
    }
}

} // namespace geiss4pi
