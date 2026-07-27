#pragma once

#include "geiss4pi/Types.h"
#include "scene/SceneState.h"

#include <array>
#include <cstddef>
#include <initializer_list>
#include <utility>
#include <vector>

namespace geiss4pi {

// The multi-effect engine core, on the GPU: per frame, run the active effect's
// fragment shader (warp/feedback, particles, plasma, tunnel or spectrum -- see
// src/gfx/Shaders.h), draw the audio waveform on top (additive, unless the
// preset disables it), apply a beat flash, then present.
// See docs/architecture.md#gfx.
class Renderer {
public:
    Renderer() = default;
    ~Renderer();

    // `useGLES` selects the GLSL ES 100 shader dialect and drops GLES2-core
    // (VAO-free) object usage; false selects desktop GLSL 330 core.
    bool init(int internalWidth, int internalHeight, bool useGLES);
    void resize(int displayWidth, int displayHeight);
    void renderFrame(const RenderParams& params, const std::vector<float>& waveform,
                      const std::array<float, 32>& spectrumBins, float time);
    void shutdown();

    // Test-only accessors (docs/workplan.md#A2 self-test): the feedback FBO
    // that currently holds the latest rendered frame, and the internal
    // resolution it was allocated at, so a test harness can glReadPixels it
    // without depending on the display/present path at all.
    unsigned currentFboForTests() const { return fbos_[currentIndex_]; }
    int internalWidthForTests() const { return internalW_; }
    int internalHeightForTests() const { return internalH_; }

private:
    unsigned compileShader(unsigned type, const char* src);
    unsigned linkProgram(const char* vertSrc, const char* fragSrc,
                         std::initializer_list<std::pair<int, const char*>> attribs);
    void createFbo(unsigned& fbo, unsigned& tex, int w, int h);
    void drawFullscreenQuad();
    void setEffectUniforms(unsigned program, const RenderParams& params, float time);

    bool useGLES_ = false;
    int internalW_ = 0, internalH_ = 0;
    int displayW_ = 0, displayH_ = 0;

    // True when display size is an exact integer multiple of the internal
    // size: the present pass then uses NEAREST for pixel-sharp upscaling.
    // Recomputed in resize(); presentFilterState_ tracks the last logged
    // value (-1 = never logged) so the filter choice is printed only when
    // it changes.
    bool presentNearest_ = false;
    int presentFilterState_ = -1;

    // Ping-pong feedback targets: texs_[currentIndex_] always holds the latest
    // fully-rendered frame; each renderFrame() writes into the *other* one.
    unsigned fbos_[2] = {0, 0};
    unsigned texs_[2] = {0, 0};
    int currentIndex_ = 0;

    unsigned quadVao_ = 0; // 0 on the GLES2 path (no VAO object, core-only extension there)
    unsigned quadVbo_ = 0;
    unsigned waveVao_ = 0;
    unsigned waveVbo_ = 0;
    size_t waveCapacity_ = 0;

    unsigned spectrumTex_ = 0;

    // One fragment program per EffectType, sharing the fullscreen-quad vertex shader.
    unsigned effectPrograms_[static_cast<int>(EffectType::Count)] = {0, 0, 0, 0, 0};
    unsigned presentProgram_ = 0;
    unsigned waveformProgram_ = 0;
    unsigned solidProgram_ = 0;
};

} // namespace geiss4pi
