#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace geiss4pi {

// Level 3 of the AI director (docs/ai-director.md#level-3): a "director, not
// a renderer" -- periodically sends a compact text summary of the musical
// situation to a remote LLM endpoint and receives a scene directive back
// (currently just a preset switch + human-readable reason; the full
// envelope/timing schema in docs/ai-director.md is future work).
//
// Disabled by default (see ui/Config.h). Any failure (no network, bad
// endpoint, invalid JSON, unknown preset) is swallowed and simply produces no
// directive -- L3 must never be able to break the visuals, only enrich them.
struct SceneDirective {
    std::string presetName; // empty = no preset change requested
    std::string reason;
};

class LlmDirector {
public:
    LlmDirector(std::string endpoint, std::string apiKey, std::vector<std::string> presetNames,
                float pollIntervalSeconds = 20.f);
    ~LlmDirector();

    // `summaryProvider` is called from the background thread each poll to get
    // a fresh musical-situation summary (docs/ai-director.md's "summary" text).
    void start(std::function<std::string()> summaryProvider);
    void stop();

    // Drains and returns any directives received since the last call. Cheap;
    // safe to call every frame from the main thread.
    std::vector<SceneDirective> drainDirectives();

private:
    void run(std::function<std::string()> summaryProvider);
    bool postSummary(const std::string& summary, SceneDirective& outDirective);

    std::string endpoint_;
    std::string apiKey_;
    std::vector<std::string> presetNames_;
    float pollIntervalSeconds_;

    std::thread thread_;
    bool running_ = false;
    std::mutex queueMutex_;
    std::vector<SceneDirective> queue_;
};

} // namespace geiss4pi
