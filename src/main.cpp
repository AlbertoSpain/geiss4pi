#include "analysis/Analyzer.h"
#include "audio/AudioOutput.h"
#include "audio/RingBuffer.h"
#include "audio/SdlCaptureSource.h"
#include "audio/SyntheticSource.h"
#include "control/Control.h"
#include "director/Director.h"
#include "gfx/GlHeaders.h"
#include "gfx/Renderer.h"
#include "gfx/SdlGlContext.h"
#include <SDL.h>
#include "scene/Expression.h"
#include "scene/Preset.h"
#include "scene/SceneState.h"
#include "director/LlmDirector.h"
#include "director/MoodClassifier.h"
#include "ui/Config.h"
#include "ui/Overlay.h"
#include "ui/TextRenderer.h"
#if defined(GEISS4PI_HAVE_PIPEWIRE)
#include "audio/PipeWireSource.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

#if defined(__linux__)
namespace {

// Bluetooth pairing support for the setup wizard (Pi appliance only). The
// wizard's GL UI is a pure front-end: all BlueZ interaction lives in the
// external image/bt-helper.sh so it can be edited and tested over SSH without
// recompiling (docs/controls.md#first-boot-setup-wizard).
std::string findBtHelper() {
    for (const char* cand : {"/opt/geiss4pi/bt-helper.sh", "image/bt-helper.sh"}) {
        if (access(cand, X_OK) == 0) return cand;
    }
    return {};
}

// Live status line for the Pairing step, polled every rendered frame --
// throttled to one helper invocation per 2 s. Each poll (re-)enables
// discoverable mode (idempotent, and it outlives BlueZ's DiscoverableTimeout
// while the user is on this step), then reports who is connected.
std::string btPairingStatus(const std::string& helper) {
    static std::string cached = "Enabling Bluetooth visibility...";
    static auto lastPoll = std::chrono::steady_clock::time_point{};
    auto now = std::chrono::steady_clock::now();
    if (now - lastPoll < std::chrono::seconds(2)) return cached;
    lastPoll = now;

    std::system((helper + " discoverable-on >/dev/null 2>&1 &").c_str());
    FILE* p = popen((helper + " status 2>/dev/null").c_str(), "r");
    if (!p) return cached;
    char line[256] = {0};
    if (!std::fgets(line, sizeof(line), p)) line[0] = '\0';
    pclose(p);
    std::string s(line);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    if (s.rfind("CONNECTED ", 0) == 0) {
        cached = "\xE2\x9C\x93 Paired with " + s.substr(10);
    } else if (s.rfind("WAITING ", 0) == 0) {
        cached = "Visible as \"" + s.substr(8) + "\"  \xC2\xB7  waiting for your phone...";
    } else if (s.rfind("ERROR ", 0) == 0) {
        cached = "Bluetooth problem: " + s.substr(6);
    }
    return cached;
}

// Menu text for the self-update (image/self-update.sh), which runs detached for
// several minutes: without this, working, done and failed all look the same.
class UpdateStatus {
public:
    void start() {
        pressed_ = true;
        pressedAt_ = std::chrono::steady_clock::now();
        pressedFileTime_ = fs::file_time_type::clock::now() - std::chrono::seconds(1);
        lastPoll_ = {};
        std::system("sudo -n /opt/geiss4pi/self-update.sh >/dev/null 2>&1 &");
    }

    std::string text() {
        auto now = std::chrono::steady_clock::now();
        if (now - lastPoll_ < std::chrono::milliseconds(500)) return cached_;
        lastPoll_ = now;
        cached_ = read(now);
        return cached_;
    }

private:
    std::string read(std::chrono::steady_clock::time_point now) {
        static const char* kStatusFile = "/run/geiss4pi-update-status";
        std::error_code ec;
        auto written = fs::last_write_time(kStatusFile, ec);
        if (pressed_ && (ec || written < pressedFileTime_)) { // nothing from this run yet
            return now - pressedAt_ < std::chrono::seconds(15) ? "Starting..." : "Could not start";
        }
        std::string stage, detail;
        std::ifstream(kStatusFile) >> stage >> detail;
        if (stage == "download") return "Downloading...";
        if (stage == "build") return "Building " + buildPercent();
        if (stage == "install") return "Installing...";
        if (stage == "current") return "Already up to date";
        if (stage == "done") return "Updated";
        if (stage == "failed") return "Failed (" + detail + ")";
        return {};
    }

    // Latest "[ 45%]" that make printed into the update log.
    static std::string buildPercent() {
        std::ifstream log("/opt/geiss4pi/update.log", std::ios::ate);
        if (!log) return "...";
        auto size = static_cast<std::streamoff>(log.tellg());
        log.seekg(std::max<std::streamoff>(0, size - 4096));
        std::string tail((std::istreambuf_iterator<char>(log)), {});
        tail.erase(0, std::min(tail.rfind("=== geiss4pi"), tail.size())); // not the previous run's
        size_t end = tail.rfind("%]");
        size_t begin = end == std::string::npos ? end : tail.rfind('[', end);
        if (begin == std::string::npos) return "...";
        int percent = std::atoi(tail.c_str() + begin + 1);
        return std::to_string(percent) + "%";
    }

    bool pressed_ = false;
    std::chrono::steady_clock::time_point pressedAt_, lastPoll_;
    fs::file_time_type pressedFileTime_;
    std::string cached_;
};

} // namespace
#endif
using namespace geiss4pi;

namespace {

std::vector<Preset> loadPresets() {
    const char* candidates[] = {"presets", "../presets", "../../presets"};
    std::vector<Preset> presets;
    for (const char* dir : candidates) {
        if (!fs::exists(dir) || !fs::is_directory(dir)) continue;
        // fs::directory_iterator has no defined order (varies by filesystem --
        // ext4 on the Pi returned a different order than APFS on macOS, which is
        // how "Strobe" ended up loading first on real hardware). Collect and sort
        // by filename so the 1-9 preset order is identical everywhere; preset
        // files are numbered (01_, 02_, ...) precisely to make that order curated.
        std::vector<fs::path> jsonFiles;
        for (const auto& entry : fs::directory_iterator(dir)) {
            if (entry.path().extension() == ".json") jsonFiles.push_back(entry.path());
        }
        std::sort(jsonFiles.begin(), jsonFiles.end());
        for (const auto& path : jsonFiles) {
            try {
                presets.push_back(Preset::loadFromFile(path.string()));
            } catch (const std::exception& e) {
                std::fprintf(stderr, "Failed to load preset %s: %s\n", path.string().c_str(), e.what());
            }
        }
        if (!presets.empty()) break;
    }
    if (presets.empty()) {
        std::fprintf(stderr, "No presets found on disk; using a single built-in default.\n");
        presets.push_back(Preset{});
    }
    return presets;
}

// Regression guard for the feedback-trail quantization freeze fixed in
// docs/workplan.md#A2: pure `prevColor * feedback` into an 8-bit FBO never
// reaches exact black (round(v*fb)==v for small v), so trails used to decay
// into a permanent dim wash instead of fading out. Seeds the feedback loop
// with a bright waveform, runs enough frames for it to fully decay, then
// reads the FBO back and asserts every channel is exactly 0.
int runDecaySelfTest(Renderer& renderer) {
    RenderParams params;
    params.effect = static_cast<int>(EffectType::WarpFeedback);
    params.mirror = 0;
    params.density = 0.5f;
    params.zoom = 1.f;
    params.rotate = 0.f;
    params.swirl = 0.f;
    params.wobble = 0.f;
    params.wobbleSpeed = 0.f;
    params.feedback = 0.99f; // worst case: slowest decay any preset uses
    params.waveformAmplitude = 0.9f;
    params.waveformThickness = 3.f;
    params.waveformBrightness = 1.f;
    params.paletteIndex = 0;
    params.paletteCyclePhase = 0.f;
    params.flash = 0.f;
    params.bass = params.mid = params.treble = params.energy = params.beatImpulse = 0.f;

    std::array<float, 32> spectrumBins{};
    spectrumBins.fill(0.f);

    // Seed frame: a loud waveform (line mode) additively draws bright color
    // into the feedback buffer -- this is what needs to fully decay away.
    std::vector<float> loudWave(512);
    for (size_t i = 0; i < loudWave.size(); ++i) {
        loudWave[i] = (i % 2 == 0) ? 0.9f : -0.9f;
    }
    params.waveformMode = 0; // line
    renderer.renderFrame(params, loudWave, spectrumBins, 0.f);

    // Decay frames: waveform seeding disabled (mode 3 == "none"), just let
    // the warp_feedback effect's decayColor() run frame after frame.
    params.waveformMode = 3;
    std::vector<float> noWave;
    constexpr int kDecayFrames = 600;
    for (int frame = 0; frame < kDecayFrames; ++frame) {
        SDL_Event ev;
        SDL_PollEvent(&ev); // keep the OS from flagging the window unresponsive
        renderer.renderFrame(params, noWave, spectrumBins, static_cast<float>(frame + 1) / 60.f);
    }

    int w = renderer.internalWidthForTests();
    int h = renderer.internalHeightForTests();
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, renderer.currentFboForTests());
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    int maxResidual = 0;
    for (size_t i = 0; i + 2 < pixels.size(); i += 4) {
        maxResidual = std::max({maxResidual, static_cast<int>(pixels[i]), static_cast<int>(pixels[i + 1]),
                                 static_cast<int>(pixels[i + 2])});
    }

    if (maxResidual == 0) {
        std::printf("selftest decay: PASS\n");
        return 0;
    }
    std::printf("selftest decay: FAIL (max residual = %d)\n", maxResidual);
    return 1;
}

// Regression test for the per-frame equation engine (docs/workplan.md#A7).
// Pure CPU: runs before any GL/window setup, so it works headless over SSH.
int runExprSelfTest() {
    ExprContext ctx;
    ctx.time = 2.f;
    ctx.bass = 0.5f;
    ctx.beat = 1.f;
    ctx.base = 0.3f;
    ctx.x = 0.25f;
    ctx.y = 1.f;
    ctx.rad = 0.5f;
    ctx.ang = -1.5f;

    struct Case {
        const char* src;
        float expect;
    };
    const Case cases[] = {
        {"1 + 2*3", 7.f},
        {"(1 + 2) * 3", 9.f},
        {"-4 + 10 % 3", -3.f},
        {"2*-3", -6.f},
        {"pow(2, 3) + sqrt(16)", 12.f},
        {"clamp(5, 0, 2)", 2.f},
        {"lerp(0, 10, 0.25)", 2.5f},
        {"floor(2.75) + fract(2.75)", 2.75f},
        {"min(sin(0), cos(0)) + max(1, 2)", 2.f},
        {"abs(-tau/2) - pi", 0.f},
        {"sign(-0.4) * exp(0) + log(1)", -1.f},
        {"base * (1 + bass) + beat", 1.45f},
        {"time * 0.5 + dt + treble - treb", 1.f},
        {"x * 4 + y - rad * 2 + ang", -0.5f}, // per-vertex warp variables
        {"1 / 0", 0.f},   // guarded division
        {"5 % 0", 0.f},   // guarded modulo
        {"sqrt(-1)", 0.f}, {"log(-1)", 0.f},
        {"pow(-1, 0.5)", 0.3f}, // NaN result falls back to base
    };
    const char* badSources[] = {"zoom + 1", "foo(1)", "clamp(1, 2)", "1 2", "(1 + 2", "3 +"};

    int failures = 0;
    for (const auto& c : cases) {
        std::string err;
        auto e = Expression::compile(c.src, &err);
        if (!e) {
            std::printf("selftest expr: FAIL compiling \"%s\": %s\n", c.src, err.c_str());
            ++failures;
            continue;
        }
        float v = e->eval(ctx);
        if (std::fabs(v - c.expect) > 1e-4f) {
            std::printf("selftest expr: FAIL \"%s\" = %f (expected %f)\n", c.src, v, c.expect);
            ++failures;
        }
    }
    for (const char* src : badSources) {
        if (Expression::compile(src)) {
            std::printf("selftest expr: FAIL \"%s\" compiled but should be a syntax error\n", src);
            ++failures;
        }
    }

    if (failures == 0) {
        std::printf("selftest expr: PASS\n");
        return 0;
    }
    return 1;
}

// Runs the real analyzer and director over a song whose structure is known and
// checks that they follow it: tempo, beats on the beat, one drop per breakdown,
// and a scene change right on it. Pure CPU, faster than real time.
int runMusicSelfTest() {
    constexpr float kBpm = 120.f;
    constexpr double kBar = 4.0 * 60.0 / kBpm;
    constexpr double kCycle = (SyntheticSong::kGrooveBars + SyntheticSong::kBreakBars) * kBar;
    constexpr int kCycles = 3;

    RingBuffer unused(2);
    Analyzer analyzer(unused);
    SyntheticSong song(kBpm);
    std::vector<Preset> presets(5);
    for (size_t i = 0; i < presets.size(); ++i) presets[i].intensity = 0.25f * static_cast<float>(i);
    SceneState scene(presets);
    Director director(scene);
    EventLatch latch;

    int failures = 0, beats = 0, beatsOff = 0, drops = 0, hits = 0;
    auto fail = [&failures](const char* what, double t) {
        std::printf("selftest music: FAIL %s at %.2fs\n", what, t);
        ++failures;
    };
    double nextFrame = 0.0, t = 0.0;
    std::array<float, Analyzer::kHop> hop;
    while (t < kCycles * kCycle + 1.0) {
        for (float& sample : hop) sample = song.next();
        analyzer.processHop(hop.data());
        t += static_cast<double>(hop.size()) / 44100.0;
        if (t < nextFrame) continue;
        nextFrame += 1.0 / 30.0; // the Pi's frame rate: events must survive it

        MusicalState m = analyzer.state();
        latch.apply(m);
        int before = scene.activePresetIndex();
        director.update(1.f / 30.f, m);
        bool changed = scene.activePresetIndex() != before;
        scene.update(1.f / 30.f, m);

        double inCycle = std::fmod(t, kCycle);
        if (m.beat && t > 8.0) {
            ++beats;
            double phase = std::fmod(t, 60.0 / kBpm);
            if (phase > 0.12 && phase < 60.0 / kBpm - 0.05) ++beatsOff;
        }
        if (m.hit && t > 8.0) ++hits;
        if (m.drop) {
            ++drops;
            if (inCycle > 0.35) fail("drop detected away from the real one", t);
            if (!changed) fail("scene did not change on the drop", t);
            if (scene.presetIntensity(scene.activePresetIndex()) < 0.6f) fail("calm scene picked for a drop", t);
        }
        if (t > 10.0 && std::fabs(m.bpm - kBpm) > 1.5f) {
            fail("wrong tempo", t);
            break;
        }
    }
    int expectedBeats = static_cast<int>((kCycles * kCycle + 1.0 - 8.0) * kBpm / 60.0);
    if (std::abs(beats - expectedBeats) > 3) fail("beats missing or doubled", t);
    if (beatsOff > beats / 20) fail("beats off the grid", t);
    if (drops != kCycles) fail("wrong number of drops", t);
    // The drops stand out; the steady kick in between must not.
    if (hits < kCycles || hits > 2 * kCycles) fail("wrong number of standout hits", t);
    if (failures == 0) std::printf("selftest music: PASS (%d beats, %d drops)\n", beats, drops);
    return failures == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    // Under systemd, stdout is a pipe into journald, so glibc block-buffers
    // it and status/[perf] lines can lag minutes behind (journalctl looked
    // empty on real hardware). Line-buffer explicitly so logs appear live.
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
#if defined(__linux__) && !GEISS4PI_GL_CORE
    // Appliance self-configuration, so a bare `./geiss4pi` over SSH behaves
    // exactly like image/geiss4pi.service (which sets the same two things;
    // both are no-ops when already applied):
    //  - With no desktop session there is nothing for SDL to auto-pick;
    //    kmsdrm renders straight to a DRM/KMS plane, no X11 needed. An
    //    explicit SDL_VIDEODRIVER (or a DISPLAY/WAYLAND session) wins.
    //  - Renice to 10: audio must always win over visuals (see the unit's
    //    comments -- a dropped frame is invisible next to dropped audio).
    //    Raising one's own niceness needs no privileges; never lowers it.
    if (!std::getenv("SDL_VIDEODRIVER") && !std::getenv("DISPLAY") && !std::getenv("WAYLAND_DISPLAY")) {
        setenv("SDL_VIDEODRIVER", "kmsdrm", 0);
    }
    if (getpriority(PRIO_PROCESS, 0) < 10) setpriority(PRIO_PROCESS, 0, 10);
    //  - libpulse (pactl: output routing, volume) and libpipewire (capture)
    //    both locate the session daemon via $XDG_RUNTIME_DIR, which a systemd
    //    *system* service (User=geiss4pi) does not get set -- without it every
    //    pactl call fails with "not available" and the capture stream cannot
    //    connect. The lingering user session's runtime dir is always
    //    /run/user/<uid>.
    if (!std::getenv("XDG_RUNTIME_DIR")) {
        char runtimeDir[64];
        std::snprintf(runtimeDir, sizeof(runtimeDir), "/run/user/%u", getuid());
        setenv("XDG_RUNTIME_DIR", runtimeDir, 0);
    }
#endif

    std::string configPath = Config::defaultPath();
    Config config = Config::load(configPath);

    // Audio source selection: "synth" (default off-Pi), "capture" (SDL mic/line-in),
    // or "pipewire" (default on Linux builds that have it -- captures whatever
    // plays on the default sink: Bluetooth A2DP, local files, USB input, all
    // the same; see docs/architecture.md#audio).
    std::string audioMode =
#if defined(GEISS4PI_HAVE_PIPEWIRE)
        "pipewire";
#else
        "synth";
#endif
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--audio") == 0 && i + 1 < argc) {
            audioMode = argv[++i];
        }
    }

    // Regression self-tests (docs/workplan.md#A2), run headless and exit --
    // never enter the interactive loop when this is set.
    std::string selfTestMode;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--selftest") == 0 && i + 1 < argc) {
            selfTestMode = argv[++i];
        }
    }
    // These selftests are pure CPU -- dispatch them before any window/GL
    // setup so they run headless (SSH, CI).
    if (selfTestMode == "expr") {
        return runExprSelfTest();
    }
    if (selfTestMode == "music") {
        return runMusicSelfTest();
    }

    // Dev utility: dump the default framebuffer to a BMP after ~1.5s and
    // exit. Lets UI/visual changes be verified without display capture
    // permissions (useful over SSH on the Pi too).
    std::string screenshotPath;
    int startPreset = -1; // 1-based; -1 = default (first preset)
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshotPath = argv[++i];
        } else if (std::strcmp(argv[i], "--preset") == 0 && i + 1 < argc) {
            startPreset = std::atoi(argv[++i]);
        }
    }

    // Audio output routing (docs/vision.md, docs/image-build.md): HDMI and/or
    // jack, independently configurable. Persisted in config (default "both");
    // a no-op on desktop dev platforms (system default device is used as-is).
    std::string outputMode = config.audioOutput;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--audio-output") == 0 && i + 1 < argc) {
            outputMode = argv[++i];
        }
    }
#if defined(__linux__)
    AudioOutputMode mode = outputMode == "hdmi"   ? AudioOutputMode::Hdmi
                            : outputMode == "jack" ? AudioOutputMode::Jack
                                                    : AudioOutputMode::Both;
    if (!AudioOutput::configureOutput(mode)) {
        // Boot race seen on real hardware: at multi-user the appliance
        // service can reach this point while the geiss4pi user's PipeWire
        // session is still spawning, so pactl can't connect ("'pactl' not
        // available") and routing + volume silently stay unapplied for the
        // whole boot. Retry off-thread until the session shows up; the
        // render loop must not stall on shell-outs. A menu change made
        // inside the retry window can be overwritten once -- harmless, both
        // paths write the same persisted config values.
        std::fprintf(stderr,
                     "Audio output routing not applied (see warnings above); retrying in background.\n");
        std::thread([mode, volume = config.volumePercent]() {
            for (int attempt = 1; attempt <= 60; ++attempt) {
                std::this_thread::sleep_for(std::chrono::seconds(2));
                if (AudioOutput::configureOutput(mode)) {
                    AudioOutput::setVolumePercent(volume);
                    std::printf("AudioOutput: routing applied after %d retries\n", attempt);
                    return;
                }
            }
            std::fprintf(stderr,
                         "AudioOutput: routing still unapplied after retries; using system default.\n");
        }).detach();
    } else {
        // Sinks start at 100%; restore the persisted software volume
        // (per-sink, so it must follow every default-sink change).
        AudioOutput::setVolumePercent(config.volumePercent);
    }
#endif

    // Quality preset: platform default, overridden by config.json's
    // "quality" (the persistent knob -- the appliance service runs with no
    // CLI args), overridden by --quality for a one-off run.
    std::string qualityMode =
#if GEISS4PI_GL_CORE
        "high";  // Desktop: default to full resolution
#else
        "medium";  // Pi: default to balanced
#endif
    if (!config.quality.empty()) qualityMode = config.quality;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--quality") == 0 && i + 1 < argc) {
            qualityMode = argv[++i];
        }
    }
    if (qualityMode != "low" && qualityMode != "medium" && qualityMode != "high") {
        std::fprintf(stderr, "Unknown quality '%s' (use: low, medium, high)\n", qualityMode.c_str());
        qualityMode = "medium";
    }

    // Frame-rate cap (Config::maxFps): rendering fewer frames is the other
    // half of the resolution lever -- on the 3B+ every rendered frame steals
    // SDRAM bandwidth and CPU time from the Bluetooth audio path, so the
    // appliance defaults to 30. Motion is dt-based, so pacing (drift speed of
    // time-driven animation) is unchanged; only the per-frame feedback steps
    // (warp zoom, trail decay) run at half rate, which reads as slightly
    // longer-lived smoke.
    int maxFps = config.maxFps;
    if (maxFps <= 0) {
#if GEISS4PI_GL_CORE
        maxFps = 0;  // desktop dev: leave pacing to vsync
#else
        maxFps = 30;  // appliance: halve render load by default
#endif
    }

    SdlGlContext glContext;
    if (!glContext.init(1280, 720, "geiss4pi")) {
        std::fprintf(stderr, "Failed to initialize GL context\n");
        return 1;
    }

    // Screenshot mode is a headless verification tool: with the screen locked
    // or the window occluded, macOS never fires a vblank and a vsync'd
    // SDL_GL_SwapWindow blocks forever, so the target frame is never reached.
    if (!screenshotPath.empty()) SDL_GL_SetSwapInterval(0);

    // Derive the internal resolution from the *actual* display mode (under
    // kmsdrm on the Pi, SDL goes fullscreen at the display's mode regardless
    // of the 1280x720 requested above). The present upscale is always
    // bilinear -- lower quality reads as a soft blur, never visible pixel
    // blocks. Dimensions are rounded down to a multiple of 4 to keep FBO
    // rows friendly. docs/workplan.md#A3. Shared with the menu's live
    // Quality item, which reallocates the feedback targets on change.
    auto internalSizeFor = [](const std::string& mode, int displayW, int displayH, int& w, int& h) {
        w = displayW;
        h = displayH;
        if (mode == "low") {
            w = (w / 3) & ~3;
            h = (h / 3) & ~3;
        } else if (mode == "medium") {
            w = (w / 2) & ~3;
            h = (h / 2) & ~3;
        } else { // high: native, capped at 1080p
            if (w > 1920) w = 1920;
            if (h > 1080) h = 1080;
        }
        if (w < 4) w = 4;
        if (h < 4) h = 4;
    };
    int internalW, internalH;
    internalSizeFor(qualityMode, glContext.width(), glContext.height(), internalW, internalH);
    std::printf("Internal render resolution: %dx%d (%s) -> display %dx%d\n", internalW, internalH,
                qualityMode.c_str(), glContext.width(), glContext.height());

    Renderer renderer;
    if (!renderer.init(internalW, internalH, glContext.usesGLES())) {
        std::fprintf(stderr, "Failed to initialize renderer\n");
        return 1;
    }
    renderer.resize(glContext.width(), glContext.height());

    if (!selfTestMode.empty()) {
        if (selfTestMode == "decay") {
            return runDecaySelfTest(renderer);
        }
        std::fprintf(stderr, "Unknown --selftest '%s' (use: decay, expr, music)\n", selfTestMode.c_str());
        return 1;
    }

    TextRenderer textRenderer;
    // Base UI font size tracks the display: /36 gives the original 20pt at
    // 720p and ~30pt at 1080p, so the overlay UI doesn't shrink on the Pi's
    // TV output.
    textRenderer.init(std::max(14, glContext.height() / 36));

    RingBuffer ring(1 << 16);
    std::unique_ptr<AudioSource> audio;
    if (audioMode == "capture") {
        audio = std::make_unique<SdlCaptureSource>();
    }
#if defined(GEISS4PI_HAVE_PIPEWIRE)
    else if (audioMode == "pipewire") {
        audio = std::make_unique<PipeWireSource>();
    }
#endif
    else {
        audio = std::make_unique<SyntheticSource>(120.f);
    }
    // The audio daemon may come up after us (boot race: the appliance service
    // starts at multi-user while the geiss4pi user's PipeWire session is
    // still spawning) -- seen on real hardware as pw_stream_connect -112 in a
    // systemd crash-restart loop. Retry for a while, then fall back to the
    // synthetic source rather than exiting: an appliance must keep showing
    // *something*, and a later manual restart can pick capture back up.
    bool audioUp = audio->start(ring);
    for (int attempt = 1; !audioUp && attempt <= 10; ++attempt) {
        std::fprintf(stderr, "Audio source '%s' failed to start (attempt %d/10); retrying in 3s\n",
                     audio->name(), attempt);
        audio->stop(); // tear down any partial state before retrying
        SDL_Delay(3000);
        audioUp = audio->start(ring);
    }
    if (!audioUp) {
        std::fprintf(stderr, "Audio source '%s' unavailable; falling back to synthetic audio\n",
                     audio->name());
        audio = std::make_unique<SyntheticSource>(120.f);
        if (!audio->start(ring)) {
            std::fprintf(stderr, "Failed to start audio source '%s'\n", audio->name());
            return 1;
        }
    }
    std::printf("Audio source: %s\n", audio->name());

    Analyzer analyzer(ring);
    analyzer.start();

    std::vector<Preset> presets = loadPresets();
    std::printf("Loaded %zu preset(s)\n", presets.size());

    SceneState scene(presets);
    scene.setPace(config.motionSpeed);
    if (startPreset >= 1) {
        scene.selectPreset(startPreset - 1);
    }
    Director director(scene);
    director.setEnabled(config.directorEnabled);
    director.setMaxSceneSeconds(static_cast<float>(config.maxSceneSeconds));

    // Level 2: heuristic mood classifier (placeholder for a future TFLite
    // model -- see docs/ai-director.md#level-2). Always attached; it only
    // ever biases which preset L1 lands on, never draws anything.
    HeuristicMoodClassifier moodClassifier;
    director.setMoodClassifier(&moodClassifier);

    // Level 3: remote LLM director, opt-in via config (docs/ai-director.md#level-3).
    std::unique_ptr<LlmDirector> llmDirector;
    std::mutex summaryMutex;
    std::string summaryPresetName = scene.activePresetName();
    if (config.llmEnabled && !config.llmEndpoint.empty()) {
        llmDirector = std::make_unique<LlmDirector>(config.llmEndpoint, config.llmApiKey, scene.presetNames());
        director.setLlmDirector(llmDirector.get());
        llmDirector->start([&analyzer, &summaryMutex, &summaryPresetName]() -> std::string {
            MusicalState m = analyzer.state();
            std::string presetName;
            {
                std::lock_guard<std::mutex> lock(summaryMutex);
                presetName = summaryPresetName;
            }
            char buf[256];
            std::snprintf(buf, sizeof(buf), "bpm=%.0f energy=%.2f bass=%.2f current_preset=%s", m.bpm,
                          m.energy, m.bass, presetName.c_str());
            return buf;
        });
        std::printf("L3 LLM director enabled: %s\n", config.llmEndpoint.c_str());
    }

    Overlay overlay;

    // Shared config actions, reused by both the settings menu (Esc, in-session)
    // and the first-boot setup wizard (full-takeover, docs/controls.md
    // #first-boot-setup-wizard) -- "configure" and "explain" are the same
    // action taken from two different entry points, not two implementations.
    auto outputOnChange = [&config, &configPath](int idx) {
#if defined(__linux__)
        AudioOutputMode m = idx == 0 ? AudioOutputMode::Hdmi : idx == 1 ? AudioOutputMode::Jack
                                                                        : AudioOutputMode::Both;
        AudioOutput::configureOutput(m);
        // Volume is per-sink; the sink we just switched to may still be at
        // its 100% default.
        AudioOutput::setVolumePercent(config.volumePercent);
#endif
        config.audioOutput = idx == 0 ? "hdmi" : idx == 1 ? "jack" : "both";
        config.save(configPath);
    };
    int outputSelected = outputMode == "hdmi" ? 0 : outputMode == "jack" ? 1 : 2;

    auto directorOnChange = [&director, &config, &configPath](int idx) {
        director.setEnabled(idx == 1);
        config.directorEnabled = (idx == 1);
        config.save(configPath);
    };
    int directorSelected = config.directorEnabled ? 1 : 0;

    std::vector<MenuItem> menuItems;
    {
        MenuItem outputItem;
        outputItem.label = "Audio Output";
        outputItem.options = {"HDMI", "Jack", "Both"};
        outputItem.selected = outputSelected;
        outputItem.onChange = outputOnChange;
        menuItems.push_back(outputItem);
    }
#if defined(__linux__)
    {
        // Software master volume (Linux/appliance only -- desktop dev uses
        // the OS mixer). 100% by default: attenuating in software costs
        // dynamic range, so turn the amp down first and use this for couch
        // convenience.
        MenuItem volumeItem;
        volumeItem.label = "Volume";
        volumeItem.options = {"20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};
        int volumeSelected = 8;
        for (int i = 0; i < 9; ++i) {
            if (20 + i * 10 == config.volumePercent) volumeSelected = i;
        }
        volumeItem.selected = volumeSelected;
        volumeItem.onChange = [&config, &configPath](int idx) {
            config.volumePercent = 20 + idx * 10;
            AudioOutput::setVolumePercent(config.volumePercent);
            config.save(configPath);
        };
        menuItems.push_back(volumeItem);
    }
#endif
    {
        // Dims the visuals only; menu and HUD stay readable.
        MenuItem brightnessItem;
        brightnessItem.label = "Brightness";
        brightnessItem.options = {"40%", "55%", "70%", "85%", "100%"};
        config.brightnessPercent = std::clamp(config.brightnessPercent, 40, 100);
        brightnessItem.selected = (config.brightnessPercent - 40 + 7) / 15;
        renderer.setBrightness(static_cast<float>(config.brightnessPercent) / 100.f);
        brightnessItem.onChange = [&renderer, &config, &configPath](int idx) {
            config.brightnessPercent = 40 + idx * 15;
            renderer.setBrightness(static_cast<float>(config.brightnessPercent) / 100.f);
            config.save(configPath);
        };
        menuItems.push_back(brightnessItem);
    }
    {
        // Internal render resolution (docs/workplan.md#A3): the main lever
        // when the Pi struggles (frame pacing, or HDMI audio xruns under GPU
        // load -- image/README.md#troubleshooting). Applied live: the
        // feedback targets are reallocated, trails refill within seconds.
        MenuItem qualityItem;
        qualityItem.label = "Quality";
        qualityItem.options = {"Low", "Medium", "High"};
        qualityItem.selected = qualityMode == "low" ? 0 : qualityMode == "medium" ? 1 : 2;
        qualityItem.onChange = [&renderer, &glContext, &config, &configPath, internalSizeFor](int idx) {
            config.quality = idx == 0 ? "low" : idx == 1 ? "medium" : "high";
            int w, h;
            internalSizeFor(config.quality, glContext.width(), glContext.height(), w, h);
            renderer.setInternalResolution(w, h);
            config.save(configPath);
        };
        menuItems.push_back(qualityItem);
    }
    {
        // Companion lever to Quality: fewer frames instead of fewer pixels.
        MenuItem fpsItem;
        fpsItem.label = "FPS Limit";
        fpsItem.options = {"30", "60"};
        fpsItem.selected = (maxFps > 0 && maxFps <= 30) ? 0 : 1;
        fpsItem.onChange = [&maxFps, &config, &configPath](int idx) {
            maxFps = idx == 0 ? 30 : 60;
            config.maxFps = maxFps;
            config.save(configPath);
        };
        menuItems.push_back(fpsItem);
    }
    {
        MenuItem directorItem;
        directorItem.label = "Auto Director";
        directorItem.options = {"Off", "On"};
        directorItem.selected = directorSelected;
        directorItem.onChange = directorOnChange;
        menuItems.push_back(directorItem);
    }
    {
        // What makes the Auto Director change scene. "Music" leaves it to the
        // song; a time adds a ceiling for stretches where nothing happens
        // (still landing on a downbeat). Drops and new sections always count.
        static const int kSceneSeconds[] = {0, 10, 20, 30, 60};
        MenuItem intervalItem;
        intervalItem.label = "Scene Change";
        intervalItem.options = {"Music", "Max 10s", "Max 20s", "Max 30s", "Max 60s"};
        int intervalSelected = 0;
        for (int i = 0; i < 5; ++i) {
            if (kSceneSeconds[i] == config.maxSceneSeconds) intervalSelected = i;
        }
        intervalItem.selected = intervalSelected;
        intervalItem.onChange = [&director, &config, &configPath](int idx) {
            config.maxSceneSeconds = kSceneSeconds[idx];
            director.setMaxSceneSeconds(static_cast<float>(config.maxSceneSeconds));
            config.save(configPath);
        };
        menuItems.push_back(intervalItem);
    }
    {
        // Global animation pace. The shader clock and the per-frame warp
        // params both scale with it (SceneState::setPace + the render loop's
        // animation clock), so everything slows/speeds coherently.
        static const float kPaceValues[] = {0.4f, 0.55f, 0.7f, 0.85f, 1.0f, 1.3f};
        MenuItem paceItem;
        paceItem.label = "Motion Speed";
        paceItem.options = {"40%", "55%", "70%", "85%", "100%", "130%"};
        int paceSelected = 0;
        for (int i = 1; i < 6; ++i) {
            if (std::fabs(kPaceValues[i] - config.motionSpeed) <
                std::fabs(kPaceValues[paceSelected] - config.motionSpeed)) {
                paceSelected = i;
            }
        }
        paceItem.selected = paceSelected;
        paceItem.onChange = [&scene, &config, &configPath](int idx) {
            config.motionSpeed = kPaceValues[idx];
            scene.setPace(config.motionSpeed);
            config.save(configPath);
        };
        menuItems.push_back(paceItem);
    }
    {
        MenuItem setupItem;
        setupItem.label = "Replay Setup Wizard";
        setupItem.onConfirm = [&overlay]() { overlay.startSetup(); };
        menuItems.push_back(setupItem);
    }
    {
        // Clean quit through the same SDL_QUIT path as closing the window.
        // On the appliance the unit uses Restart=on-failure, so a menu exit
        // stays exited instead of being respawned two seconds later.
        MenuItem exitItem;
        exitItem.label = "Exit Visualizer (Shift+Q)";
        exitItem.onConfirm = []() {
            SDL_Event quit{};
            quit.type = SDL_QUIT;
            SDL_PushEvent(&quit);
        };
        menuItems.push_back(exitItem);
    }
#if defined(__linux__)
    {
        // Manual update path (image/README.md#updating): plug Ethernet (DHCP,
        // no configuration needed), pick this, confirm, unplug once the
        // engine restarts itself (or the Pi reboots) -- no SSH, no typing
        // beyond Enter. Runs image/self-update.sh (git pull + rebuild +
        // reinstall) via the sudoers whitelist; the row shows how it's going
        // and the details are logged to /opt/geiss4pi/update.log.
        static UpdateStatus updateStatus;
        MenuItem updateItem;
        updateItem.label = "Update From Repo";
        updateItem.onConfirm = []() { updateStatus.start(); };
        updateItem.statusProvider = []() { return updateStatus.text(); };
        menuItems.push_back(updateItem);
    }
    {
        // Power the whole appliance off. Runs as an unprivileged user, so it
        // needs the sudoers drop-in (image/geiss4pi-sudoers); the plain
        // systemctl fallback covers a dev install run from an interactive
        // session, where logind/polkit allows poweroff without root.
        MenuItem powerItem;
        powerItem.label = "Shut Down";
        powerItem.onConfirm = []() {
            if (std::system("sudo -n systemctl poweroff >/dev/null 2>&1") != 0) {
                std::system("systemctl poweroff >/dev/null 2>&1");
            }
        };
        menuItems.push_back(powerItem);
    }
#endif
    {
        MenuItem closeItem;
        closeItem.label = "Close";
        closeItem.onConfirm = [&overlay]() { overlay.closeMenu(); };
        menuItems.push_back(closeItem);
    }
    overlay.setMenuItems(std::move(menuItems));

    // First-boot setup wizard: a dedicated, full-takeover screen (like
    // RetroPie/EmulationStation's first-run config UI) that mixes
    // configuration steps with explanation, never blended with the live
    // visualizer (docs/vision.md, docs/controls.md#first-boot-setup-wizard).
    // Appliance-only steps (Bluetooth pairing, audio routing) simply aren't
    // added on desktop builds -- the step list is data, so each platform gets
    // its own wizard without hiding anything at render time.
#if defined(__linux__)
    const std::string btHelper = findBtHelper();
#endif
    std::vector<SetupStep> setupSteps;
    setupSteps.push_back({"Welcome", "Welcome to geiss4pi! Let's get you set up.", {}, 0, nullptr});
#if defined(__linux__)
    {
        SetupStep pairingStep;
        pairingStep.title = "Pairing";
        pairingStep.body = "Pair your phone over Bluetooth to stream music to this device.";
        if (!btHelper.empty()) {
            pairingStep.statusProvider = [btHelper]() { return btPairingStatus(btHelper); };
        }
        setupSteps.push_back(std::move(pairingStep));
    }
    setupSteps.push_back({"Audio Output", "Choose where sound comes out:", {"HDMI", "Jack", "Both"},
                          outputSelected, outputOnChange});
#endif
    setupSteps.push_back({"Controls",
                          "1-0 presets, N/P next/prev, Space random, arrows zoom/rotate, E effect, K mirror. "
                          "Shift+Q closes the visualizer.",
                          {},
                          0,
                          nullptr});
    setupSteps.push_back({"Auto Director", "Let geiss4pi drive itself, or stay fully manual:",
                          {"Manual", "Auto"}, directorSelected, directorOnChange});
    setupSteps.push_back(
        {"Ready", "Press Esc any time for settings, Tab for stats. Let's go!", {}, 0, nullptr});
    overlay.setSetupSteps(std::move(setupSteps));

    if (!config.firstBootDone) overlay.startSetup();

    ControlHandler control(scene, director, overlay);

    auto lastTime = std::chrono::steady_clock::now();
    float clock = 0.f;
    EventLatch eventLatch;
    std::vector<float> waveSnapshot; // reused across frames (see Analyzer::waveformSnapshot)
    float hudTimer = 0.f;
    std::string hudLine1, hudLine2;
    bool running = true;
    bool setupWasActive = overlay.isSetupActive();

    // Frame-time instrumentation (docs/workplan.md#A1): an EMA for the HUD's
    // instantaneous fps reading, plus a worst-case tracker printed every 5s to
    // stdout so it's visible over SSH on a headless Pi with no HUD attached.
    float frameMsEma = 16.7f;
    float worstMs = 0.f;
    float perfTimer = 0.f;

    // --screenshot support: reads the back buffer right before the swap of
    // frame 90 by default (~1.5s in, past any startup transients) or
    // --screenshot-frame <n>. Returns true once the file has been written so
    // the caller can exit the loop.
    int screenshotAtFrame = 90;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--screenshot-frame") == 0 && i + 1 < argc) {
            screenshotAtFrame = std::max(1, std::atoi(argv[++i]));
        }
    }
    int screenshotFrame = 0;
    auto maybeScreenshot = [&]() -> bool {
        if (screenshotPath.empty()) return false;
        if (++screenshotFrame < screenshotAtFrame) return false;
        int w = glContext.width(), h = glContext.height();
        std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        std::vector<uint8_t> flipped(pixels.size()); // GL rows are bottom-up
        for (int row = 0; row < h; ++row) {
            std::memcpy(&flipped[static_cast<size_t>(row) * w * 4],
                        &pixels[static_cast<size_t>(h - 1 - row) * w * 4], static_cast<size_t>(w) * 4);
        }
        SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormatFrom(flipped.data(), w, h, 32, w * 4,
                                                               SDL_PIXELFORMAT_RGBA32);
        if (surf) {
            SDL_SaveBMP(surf, screenshotPath.c_str());
            SDL_FreeSurface(surf);
            std::printf("Screenshot written: %s\n", screenshotPath.c_str());
        }
        return true;
    };

    while (running) {
        running = control.pollEvents();

        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - lastTime).count();
        lastTime = now;
        // Animation clock scales with the global pace so time-driven motion
        // (plasma/tunnel scroll, wobble, chaser orbits, burst particles)
        // slows along with the per-frame warp params (SceneState::update).
        clock += dt * scene.pace();

        if (overlay.isSetupActive()) {
            // Full takeover: the live visualizer is NOT rendered at all this
            // frame (docs/vision.md: no text/UI blended with the actual
            // visualization -- the setup wizard is its own separate screen,
            // not an overlay on top of it).
            glClearColor(0.05f, 0.06f, 0.09f, 1.f);
            glClear(GL_COLOR_BUFFER_BIT);
            glViewport(0, 0, glContext.width(), glContext.height());
            overlay.renderSetup(textRenderer, glContext.width(), glContext.height());
            bool shot = maybeScreenshot();
            glContext.swap();
            if (shot) break;

            setupWasActive = true;
            continue;
        }

        if (setupWasActive) {
            config.firstBootDone = true;
            config.save(configPath);
#if defined(__linux__)
            // Stop advertising once the wizard is done; already-paired
            // devices reconnect fine without discoverable mode.
            if (!btHelper.empty()) {
                std::system((btHelper + " discoverable-off >/dev/null 2>&1 &").c_str());
            }
#endif
            setupWasActive = false;
        }

        float dtMs = dt * 1000.f;
        frameMsEma = frameMsEma * 0.95f + dtMs * 0.05f;
        worstMs = std::max(worstMs, dtMs);
        perfTimer += dt;
        if (perfTimer >= 5.f) {
            perfTimer = 0.f;
            std::printf("[perf] avg=%.1fms (%.0f fps) worst=%.1fms\n", frameMsEma, 1000.f / frameMsEma, worstMs);
            worstMs = 0.f;
        }

        MusicalState music = analyzer.state();
        eventLatch.apply(music);
        director.update(dt, music);
        scene.update(dt, music);

        if (llmDirector) {
            std::lock_guard<std::mutex> lock(summaryMutex);
            summaryPresetName = scene.activePresetName();
        }

        renderer.resize(glContext.width(), glContext.height());
        analyzer.waveformSnapshot(waveSnapshot);
        renderer.renderFrame(scene.renderParams(), waveSnapshot, analyzer.spectrumSnapshot(), clock);

        if (control.hudVisible()) {
            hudTimer += dt;
            if (hudTimer > 0.2f) {
                hudTimer = 0.f;
                const RenderParams& rp = scene.renderParams();
                char buf1[128], buf2[128];
                std::snprintf(buf1, sizeof(buf1), "geiss4pi | preset: %s | effect: %s%s",
                              scene.activePresetName().c_str(), effectTypeName(static_cast<EffectType>(rp.effect)),
                              scene.hasOverrides() ? " | manual changes on (R resets)" : "");
                std::snprintf(buf2, sizeof(buf2),
                              "bpm: %5.1f  beat %d/4  drive: %.2f  %s  auto: %s  fps: %.0f (%.1f ms)", music.bpm,
                              music.beatInBar + 1, music.drive,
                              music.breakdown ? (music.tension > 0.4f ? "BUILD-UP" : "breakdown")
                              : music.locked  ? "groove"
                                              : "free time",
                              director.enabled() ? "on" : "off", 1000.f / frameMsEma, frameMsEma);
                hudLine1 = buf1;
                hudLine2 = buf2;
                std::printf("\r[HUD] %s | %s   ", hudLine1.c_str(), hudLine2.c_str());
                std::fflush(stdout);
            }
            int hudLh = textRenderer.lineHeight();
            if (hudLh <= 0) hudLh = 28;
            textRenderer.draw(hudLine1, 16, 12, 1.f, 1.f, 1.f, glContext.width(), glContext.height());
            textRenderer.draw(hudLine2, 16, 12.f + static_cast<float>(hudLh) + 4.f, 0.85f, 0.85f, 0.85f,
                              glContext.width(), glContext.height());
        }

        overlay.renderMenu(textRenderer, glContext.width(), glContext.height());

        bool shot = maybeScreenshot();
        glContext.swap();
        if (shot) break;

        // Frame-rate cap: sleep off the rest of the budget after the swap.
        // With vsync on this settles into every-other-vblank pacing (steady
        // 30 on a 60Hz mode). Skipped in screenshot mode, which wants to
        // reach the target frame as fast as possible.
        if (maxFps > 0 && screenshotPath.empty()) {
            float budgetMs = 1000.f / static_cast<float>(maxFps);
            float usedMs = std::chrono::duration<float, std::milli>(
                               std::chrono::steady_clock::now() - now)
                               .count();
            if (usedMs < budgetMs - 1.f) {
                SDL_Delay(static_cast<Uint32>(budgetMs - usedMs));
            }
        }
    }

    std::printf("\n");
    analyzer.stop();
    audio->stop();
    glContext.shutdown();
    return 0;
}
