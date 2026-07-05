#include "director/LlmDirector.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>

namespace geiss4pi {

using json = nlohmann::json;

namespace {
size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}
} // namespace

LlmDirector::LlmDirector(std::string endpoint, std::string apiKey, std::vector<std::string> presetNames,
                          float pollIntervalSeconds)
    : endpoint_(std::move(endpoint)),
      apiKey_(std::move(apiKey)),
      presetNames_(std::move(presetNames)),
      pollIntervalSeconds_(pollIntervalSeconds) {}

LlmDirector::~LlmDirector() { stop(); }

void LlmDirector::start(std::function<std::string()> summaryProvider) {
    if (running_) return;
    running_ = true;
    thread_ = std::thread(&LlmDirector::run, this, std::move(summaryProvider));
}

void LlmDirector::stop() {
    if (!running_) return;
    running_ = false;
    if (thread_.joinable()) thread_.join();
}

std::vector<SceneDirective> LlmDirector::drainDirectives() {
    std::lock_guard<std::mutex> lock(queueMutex_);
    std::vector<SceneDirective> out;
    out.swap(queue_);
    return out;
}

bool LlmDirector::postSummary(const std::string& summary, SceneDirective& outDirective) {
    if (endpoint_.empty()) return false;

    CURL* curl = curl_easy_init();
    if (!curl) return false;

    json body;
    body["summary"] = summary;
    body["presets"] = presetNames_;
    std::string bodyStr = body.dump();

    std::string response;
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    if (!apiKey_.empty()) {
        headers = curl_slist_append(headers, ("Authorization: Bearer " + apiKey_).c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, endpoint_.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, bodyStr.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);

    CURLcode res = curl_easy_perform(curl);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        std::fprintf(stderr, "LlmDirector: request failed: %s\n", curl_easy_strerror(res));
        return false;
    }

    try {
        json j = json::parse(response);
        std::string preset = j.value("preset", "");
        std::string reason = j.value("reason", "");
        if (preset.empty()) return false;
        bool known = false;
        for (const auto& name : presetNames_) {
            if (name == preset) {
                known = true;
                break;
            }
        }
        if (!known) {
            std::fprintf(stderr, "LlmDirector: response named unknown preset '%s', ignoring\n", preset.c_str());
            return false;
        }
        outDirective.presetName = preset;
        outDirective.reason = reason;
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "LlmDirector: invalid JSON response: %s\n", e.what());
        return false;
    }
}

void LlmDirector::run(std::function<std::string()> summaryProvider) {
    static std::once_flag curlInitFlag;
    std::call_once(curlInitFlag, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });

    auto next = std::chrono::steady_clock::now();
    while (running_) {
        next += std::chrono::milliseconds(static_cast<long>(pollIntervalSeconds_ * 1000));

        std::string summary = summaryProvider ? summaryProvider() : std::string();
        SceneDirective directive;
        if (postSummary(summary, directive)) {
            std::lock_guard<std::mutex> lock(queueMutex_);
            queue_.push_back(directive);
        }

        // Sleep in small increments so `stop()` is responsive.
        while (running_ && std::chrono::steady_clock::now() < next) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
    }
}

} // namespace geiss4pi
