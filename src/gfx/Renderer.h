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
    // Live quality change (menu): reallocate the feedback targets at a new
    // internal size. Trails restart from black and refill within seconds.
    void setInternalResolution(int internalWidth, int internalHeight);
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

    // Warp mesh (docs/workplan.md#A7.3): evaluates the active presets'
    // per-vertex equations on the coarse grid and draws it in place of the
    // fullscreen quad for the effect pass. Assumes program/uniforms/textures
    // are already bound.
    void drawWarpMesh(const RenderParams& params);

    // Overlay layer (docs/workplan.md#A5): beat-triggered radial bursts and
    // orbiting chasers, drawn as additive GL_POINTS into the feedback FBO
    // right after the waveform seed pass so the warp smears them into trails.
    void drawOverlays(const RenderParams& params, float time);

    bool useGLES_ = false;
    int internalW_ = 0, internalH_ = 0;
    int displayW_ = 0, displayH_ = 0;

    // Present is always bilinear (see resize()); this only tracks whether the
    // filter/resolution line has been logged yet (-1 = not yet).
    int presentFilterState_ = -1;

    // Ping-pong feedback targets: texs_[currentIndex_] always holds the latest
    // fully-rendered frame; each renderFrame() writes into the *other* one.
    unsigned fbos_[2] = {0, 0};
    unsigned texs_[2] = {0, 0};
    int currentIndex_ = 0;

    unsigned quadVao_ = 0; // 0 on the GLES2 path (no VAO object, core-only extension there)
    unsigned quadVbo_ = 0;

    // Warp mesh: interleaved (posX, posY, dispX, dispY) per vertex; positions
    // are static, displacements re-evaluated on the CPU each frame from the
    // preset's per-vertex equations (schema v4c) and re-uploaded.
    unsigned meshVao_ = 0;
    unsigned meshVbo_ = 0;
    unsigned meshIbo_ = 0;
    int meshIndexCount_ = 0;
    std::vector<float> meshVerts_;
    unsigned waveVao_ = 0;
    unsigned waveVbo_ = 0;
    size_t waveCapacity_ = 0;

    unsigned spectrumTex_ = 0;

    // Burst overlay particle pool (CPU-side; only live particles are kept).
    // Overlay timing derives from the render clock: lastOverlayTime_ yields
    // per-frame dt (< 0 until the first overlay frame), lastBurstSpawn_
    // rate-limits spawns to one burst per 0.15 s.
    struct BurstParticle {
        float x, y;
        float vx, vy;
        float age;
        float hue;
    };
    std::vector<BurstParticle> burstPool_;
    float lastOverlayTime_ = -1.f;
    float lastBurstSpawn_ = -1e9f;

    // v5 event overlays (docs/presets.md#overlays). Comets cruise across the
    // screen on gently curving paths and respawn at an edge when they leave;
    // stars fly toward the viewer with a perspective projection; the grid has
    // no per-frame state -- it is stamped into the feedback FBO once per
    // interval and the warp dissolves it like smoke.
    struct Comet {
        float x, y;
        float heading; // radians
        float turn;    // heading drift, radians/s
        float hue;
    };
    std::vector<Comet> comets_;
    struct Star {
        float x, y, z; // z: 1 = far, ~0 = at the viewer
        // Last frame's projected position: the draw emits a few points
        // interpolated from here to the current projection, so fast stars
        // leave continuous streaks instead of a dotted line.
        float prevPx, prevPy;
    };
    std::vector<Star> stars_;
    float lastGridStamp_ = -1e9f;

    // One fragment program per EffectType, sharing the fullscreen-quad vertex shader.
    unsigned effectPrograms_[static_cast<int>(EffectType::Count)] = {0, 0, 0, 0, 0};
    // warp_feedback variant fed by the warp mesh (adds the interpolated
    // per-vertex displacement to the feedback sample position).
    unsigned meshWarpProgram_ = 0;
    unsigned presentProgram_ = 0;
    unsigned waveformProgram_ = 0;
    unsigned solidProgram_ = 0;
};

} // namespace geiss4pi
