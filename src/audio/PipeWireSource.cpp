// PipeWire capture source (Linux/Raspberry Pi appliance only). Not built or
// tested on macOS (no PipeWire there) -- this file is only compiled when
// libpipewire-0.3 is found by CMake. Written to the standard PipeWire
// "audio-capture" client pattern (pw_thread_loop + pw_stream); please report
// any build/runtime issues found on real hardware so they can be fixed.
#include "audio/PipeWireSource.h"

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/pod/builder.h>

#include <cstdio>

namespace geiss4pi {

namespace {
constexpr uint32_t kSampleRate = 44100;

void onProcess(void* userdata);

const pw_stream_events& streamEvents() {
    static pw_stream_events events = [] {
        pw_stream_events e{};
        e.version = PW_VERSION_STREAM_EVENTS;
        e.process = onProcess;
        return e;
    }();
    return events;
}
} // namespace

struct PipeWireSource::Impl {
    RingBuffer* ring = nullptr;
    pw_thread_loop* loop = nullptr;
    pw_stream* stream = nullptr;
    bool started = false;
};

namespace {
void onProcess(void* userdata) {
    auto* impl = static_cast<PipeWireSource::Impl*>(userdata);
    pw_buffer* b = pw_stream_dequeue_buffer(impl->stream);
    if (!b) return;

    spa_buffer* buf = b->buffer;
    if (buf->datas[0].data && buf->datas[0].chunk && impl->ring) {
        const auto* samples = static_cast<const float*>(buf->datas[0].data);
        uint32_t nSamples = buf->datas[0].chunk->size / sizeof(float);
        impl->ring->write(samples, nSamples);
    }

    pw_stream_queue_buffer(impl->stream, b);
}
} // namespace

PipeWireSource::PipeWireSource() : impl_(std::make_unique<Impl>()) {}

PipeWireSource::~PipeWireSource() { stop(); }

bool PipeWireSource::start(RingBuffer& out) {
    impl_->ring = &out;

    pw_init(nullptr, nullptr);

    impl_->loop = pw_thread_loop_new("geiss4pi-pipewire", nullptr);
    if (!impl_->loop) {
        std::fprintf(stderr, "PipeWire: failed to create thread loop\n");
        return false;
    }

    pw_thread_loop_lock(impl_->loop);

    // `stream.capture.sink=true` is what makes this an input stream that
    // listens to the default sink's monitor, i.e. "whatever is playing" --
    // Bluetooth A2DP, local files, USB input, all the same to the engine.
    // This stream only observes the sink monitor to drive the visuals. It
    // must never become part of the audio playback deadline: if the Pi is
    // overloaded, dropping/staling visualization samples is preferable to
    // making the HDMI/jack graph wait and producing an audible xrun.
    //
    // Keep PW_STREAM_FLAG_RT_PROCESS below (the callback is RT-safe and should
    // normally consume each buffer promptly). PW_KEY_NODE_ASYNC changes graph
    // scheduling, not the stream dequeue/queue contract; do not confuse it
    // with PW_STREAM_FLAG_ASYNC, which would require a different callback
    // design.
    pw_properties* props = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_ROLE, "Music",
        PW_KEY_STREAM_CAPTURE_SINK, "true", PW_KEY_NODE_ASYNC, "true", nullptr);

    impl_->stream = pw_stream_new_simple(pw_thread_loop_get_loop(impl_->loop), "geiss4pi-capture", props,
                                          &streamEvents(), impl_.get());
    if (!impl_->stream) {
        std::fprintf(stderr, "PipeWire: failed to create stream\n");
        pw_thread_loop_unlock(impl_->loop);
        return false;
    }

    uint8_t podBuffer[1024];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(podBuffer, sizeof(podBuffer));
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.channels = 1;
    info.rate = kSampleRate;
    const spa_pod* params[1];
    params[0] = spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info);

    auto flags = static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                               PW_STREAM_FLAG_RT_PROCESS);
    int ret = pw_stream_connect(impl_->stream, PW_DIRECTION_INPUT, PW_ID_ANY, flags, params, 1);

    pw_thread_loop_unlock(impl_->loop);

    if (ret < 0) {
        std::fprintf(stderr, "PipeWire: pw_stream_connect failed: %d\n", ret);
        return false;
    }

    if (pw_thread_loop_start(impl_->loop) != 0) {
        std::fprintf(stderr, "PipeWire: failed to start thread loop\n");
        return false;
    }

    impl_->started = true;
    return true;
}

void PipeWireSource::stop() {
    // Gate on the loop, not on `started`: a failed start() leaves a created
    // loop (and possibly a connecting stream) behind, and the caller may
    // retry -- stop() must tear that partial state down too.
    impl_->started = false;

    if (impl_->loop) {
        pw_thread_loop_lock(impl_->loop);
        if (impl_->stream) {
            pw_stream_destroy(impl_->stream);
            impl_->stream = nullptr;
        }
        pw_thread_loop_unlock(impl_->loop);
        pw_thread_loop_stop(impl_->loop);
        pw_thread_loop_destroy(impl_->loop);
        impl_->loop = nullptr;
    }
}

} // namespace geiss4pi
