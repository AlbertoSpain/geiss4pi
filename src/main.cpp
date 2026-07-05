#include "analysis/Analyzer.h"
#include "audio/AudioOutput.h"
#include "audio/RingBuffer.h"
#include "audio/SdlCaptureSource.h"
#include "audio/SyntheticSource.h"
#include "control/Control.h"
#include "director/Director.h"
#include "gfx/Renderer.h"
#include "gfx/SdlGlContext.h"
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

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace geiss4pi;

namespace {

std::vector<Preset> loadPresets() {
    const char* candidates[] = {"presets", "../presets", "../../presets"};
    std::vector<Preset> presets;
    for (const char* dir : candidates) {
        if (!fs::exists(dir) || !fs::is_directory(dir)) continue;
        for (const auto& entry : fs::directory_iterator(dir)) {
            if (entry.path().extension() == ".json") {
                try {
                    presets.push_back(Preset::loadFromFile(entry.path().string()));
                } catch (const std::exception& e) {
                    std::fprintf(stderr, "Failed to load preset %s: %s\n", entry.path().string().c_str(),
                                 e.what());
                }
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

} // namespace

int main(int argc, char** argv) {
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
        std::fprintf(stderr, "Audio output routing not applied (see warnings above); using system default.\n");
    }
#endif

    SdlGlContext glContext;
    if (!glContext.init(1280, 720, "geiss4pi")) {
        std::fprintf(stderr, "Failed to initialize GL context\n");
        return 1;
    }

    Renderer renderer;
    if (!renderer.init(1280, 720, glContext.usesGLES())) {
        std::fprintf(stderr, "Failed to initialize renderer\n");
        return 1;
    }
    renderer.resize(glContext.width(), glContext.height());

    TextRenderer textRenderer;
    textRenderer.init();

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
    if (!audio->start(ring)) {
        std::fprintf(stderr, "Failed to start audio source '%s'\n", audio->name());
        return 1;
    }
    std::printf("Audio source: %s\n", audio->name());

    Analyzer analyzer(ring);
    analyzer.start();

    std::vector<Preset> presets = loadPresets();
    std::printf("Loaded %zu preset(s)\n", presets.size());

    SceneState scene(presets);
    Director director(scene);
    director.setEnabled(config.directorEnabled);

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
    std::vector<MenuItem> menuItems;
    {
        MenuItem outputItem;
        outputItem.label = "Audio Output";
        outputItem.options = {"HDMI", "Jack", "Both"};
        outputItem.selected = outputMode == "hdmi" ? 0 : outputMode == "jack" ? 1 : 2;
        outputItem.onChange = [&config, &configPath](int idx) {
#if defined(__linux__)
            AudioOutputMode m = idx == 0 ? AudioOutputMode::Hdmi : idx == 1 ? AudioOutputMode::Jack
                                                                            : AudioOutputMode::Both;
            AudioOutput::configureOutput(m);
#endif
            config.audioOutput = idx == 0 ? "hdmi" : idx == 1 ? "jack" : "both";
            config.save(configPath);
        };
        menuItems.push_back(outputItem);
    }
    {
        MenuItem directorItem;
        directorItem.label = "Auto Director";
        directorItem.options = {"Off", "On"};
        directorItem.selected = config.directorEnabled ? 1 : 0;
        directorItem.onChange = [&director, &config, &configPath](int idx) {
            director.setEnabled(idx == 1);
            config.directorEnabled = (idx == 1);
            config.save(configPath);
        };
        menuItems.push_back(directorItem);
    }
    {
        MenuItem tutorialItem;
        tutorialItem.label = "Show Tutorial";
        tutorialItem.onConfirm = [&overlay]() { overlay.startTutorial(); };
        menuItems.push_back(tutorialItem);
    }
    {
        MenuItem closeItem;
        closeItem.label = "Close";
        closeItem.onConfirm = [&overlay]() { overlay.closeMenu(); };
        menuItems.push_back(closeItem);
    }
    overlay.setMenuItems(std::move(menuItems));

    if (!config.firstBootDone) overlay.startTutorial();

    ControlHandler control(scene, director, overlay);

    auto lastTime = std::chrono::steady_clock::now();
    float clock = 0.f;
    float hudTimer = 0.f;
    std::string hudLine1, hudLine2;
    bool running = true;
    bool tutorialWasActive = overlay.isTutorialActive();

    while (running) {
        running = control.pollEvents();

        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - lastTime).count();
        lastTime = now;
        clock += dt;

        MusicalState music = analyzer.state();
        director.update(dt, music);
        scene.update(dt, music);

        if (llmDirector) {
            std::lock_guard<std::mutex> lock(summaryMutex);
            summaryPresetName = scene.activePresetName();
        }

        renderer.resize(glContext.width(), glContext.height());
        renderer.renderFrame(scene.renderParams(), analyzer.waveformSnapshot(), analyzer.spectrumSnapshot(), clock);

        if (control.hudVisible()) {
            hudTimer += dt;
            if (hudTimer > 0.2f) {
                hudTimer = 0.f;
                const RenderParams& rp = scene.renderParams();
                char buf1[128], buf2[128];
                std::snprintf(buf1, sizeof(buf1), "geiss4pi | preset: %s | effect: %s",
                              scene.activePresetName().c_str(), effectTypeName(static_cast<EffectType>(rp.effect)));
                std::snprintf(buf2, sizeof(buf2), "bpm: %5.1f  energy: %.2f  density: %.2f  auto: %s", music.bpm,
                              music.energy, rp.density, director.enabled() ? "on" : "off");
                hudLine1 = buf1;
                hudLine2 = buf2;
                std::printf("\r[HUD] %s | %s   ", hudLine1.c_str(), hudLine2.c_str());
                std::fflush(stdout);
            }
            textRenderer.draw(hudLine1, 16, 12, 1.f, 1.f, 1.f, glContext.width(), glContext.height());
            textRenderer.draw(hudLine2, 16, 40, 0.85f, 0.85f, 0.85f, glContext.width(), glContext.height());
        }

        overlay.render(textRenderer, glContext.width(), glContext.height());
        if (tutorialWasActive && !overlay.isTutorialActive()) {
            config.firstBootDone = true;
            config.save(configPath);
        }
        tutorialWasActive = overlay.isTutorialActive();

        glContext.swap();
    }

    std::printf("\n");
    analyzer.stop();
    audio->stop();
    glContext.shutdown();
    return 0;
}
