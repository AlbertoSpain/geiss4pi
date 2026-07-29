#include "gfx/Renderer.h"
#include "gfx/GlHeaders.h"
#include "gfx/Shaders.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace geiss4pi {

namespace {
constexpr size_t kWaveformPoints = 512;
constexpr size_t kSpectrumTexSize = 32;

// Warp mesh resolution (docs/workplan.md#A7.3). MilkDrop's default grid is in
// the same ballpark; ~500 vertices × a handful of expression ops is invisible
// CPU cost even on the Pi, and the GPU rasterizes a 24x18 grid of quads for
// the same price as one fullscreen quad.
constexpr int kMeshQuadsX = 24;
constexpr int kMeshQuadsY = 18;
constexpr int kMeshVertsX = kMeshQuadsX + 1;
constexpr int kMeshVertsY = kMeshQuadsY + 1;

// GL enum/API availability differs by dialect and is resolved at compile time
// (each platform only ever compiles one GL header set -- see GlHeaders.h), not
// at runtime.
#if GEISS4PI_GL_CORE
constexpr GLenum kFboInternalFormat = GL_RGBA8; // desktop core: sized internal format
constexpr GLenum kSpectrumFormat = GL_RED;      // GL_LUMINANCE was removed from core
#else
constexpr GLenum kFboInternalFormat = GL_RGBA;  // GLES2 core: format == internalformat
constexpr GLenum kSpectrumFormat = GL_LUMINANCE; // GLES2 core has no GL_RED
#endif
} // namespace

Renderer::~Renderer() { shutdown(); }

unsigned Renderer::compileShader(unsigned type, const char* src) {
    unsigned shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    int ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Shader compile error: %s\n", log);
    }
    return shader;
}

unsigned Renderer::linkProgram(const char* vertSrc, const char* fragSrc,
                                std::initializer_list<std::pair<int, const char*>> attribs) {
    unsigned vs = compileShader(GL_VERTEX_SHADER, vertSrc);
    unsigned fs = compileShader(GL_FRAGMENT_SHADER, fragSrc);
    unsigned prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    for (const auto& kv : attribs) {
        glBindAttribLocation(prog, static_cast<GLuint>(kv.first), kv.second);
    }
    glLinkProgram(prog);
    int ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        std::fprintf(stderr, "Program link error: %s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

void Renderer::createFbo(unsigned& fbo, unsigned& tex, int w, int h) {
    // GLES2 core only accepts unsized internal formats (format == internalformat);
    // GL_RGBA8 as an internalformat is a desktop-GL-ism, so branch on dialect.
    GLenum internalFormat = kFboInternalFormat;

    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        std::fprintf(stderr, "Framebuffer incomplete: 0x%x\n", status);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool Renderer::init(int internalWidth, int internalHeight, bool useGLES) {
    useGLES_ = useGLES;
    internalW_ = internalWidth;
    internalH_ = internalHeight;

    createFbo(fbos_[0], texs_[0], internalW_, internalH_);
    createFbo(fbos_[1], texs_[1], internalW_, internalH_);

    for (unsigned fbo : fbos_) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, internalW_, internalH_);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Fullscreen quad: pos.xy, uv.xy
    float quad[] = {
        -1.f, -1.f, 0.f, 0.f, 1.f, -1.f, 1.f, 0.f, 1.f, 1.f, 1.f, 1.f,
        -1.f, -1.f, 0.f, 0.f, 1.f, 1.f,  1.f, 1.f, -1.f, 1.f, 0.f, 1.f,
    };
#if GEISS4PI_GL_CORE
    glGenVertexArrays(1, &quadVao_); // core profile requires a bound VAO; ES2 core has none
#endif
    glGenBuffers(1, &quadVbo_);
#if GEISS4PI_GL_CORE
    glBindVertexArray(quadVao_);
#endif
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
#if GEISS4PI_GL_CORE
    glBindVertexArray(0);
#endif

    // Warp mesh: static clip-space positions + per-frame displacements,
    // interleaved (posX, posY, dispX, dispY); indexed triangles.
    meshVerts_.assign(static_cast<size_t>(kMeshVertsX) * kMeshVertsY * 4, 0.f);
    for (int gy = 0; gy < kMeshVertsY; ++gy) {
        for (int gx = 0; gx < kMeshVertsX; ++gx) {
            size_t i = (static_cast<size_t>(gy) * kMeshVertsX + gx) * 4;
            meshVerts_[i] = static_cast<float>(gx) / kMeshQuadsX * 2.f - 1.f;
            meshVerts_[i + 1] = static_cast<float>(gy) / kMeshQuadsY * 2.f - 1.f;
        }
    }
    std::vector<uint16_t> meshIndices;
    meshIndices.reserve(static_cast<size_t>(kMeshQuadsX) * kMeshQuadsY * 6);
    for (int gy = 0; gy < kMeshQuadsY; ++gy) {
        for (int gx = 0; gx < kMeshQuadsX; ++gx) {
            uint16_t i0 = static_cast<uint16_t>(gy * kMeshVertsX + gx);
            uint16_t i1 = static_cast<uint16_t>(i0 + 1);
            uint16_t i2 = static_cast<uint16_t>(i0 + kMeshVertsX);
            uint16_t i3 = static_cast<uint16_t>(i2 + 1);
            meshIndices.insert(meshIndices.end(), {i0, i1, i2, i1, i3, i2});
        }
    }
    meshIndexCount_ = static_cast<int>(meshIndices.size());
#if GEISS4PI_GL_CORE
    glGenVertexArrays(1, &meshVao_);
    glBindVertexArray(meshVao_);
#endif
    glGenBuffers(1, &meshVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, meshVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<long>(meshVerts_.size() * sizeof(float)),
                 meshVerts_.data(), GL_DYNAMIC_DRAW);
    glGenBuffers(1, &meshIbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, meshIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<long>(meshIndices.size() * sizeof(uint16_t)),
                 meshIndices.data(), GL_STATIC_DRAW);
#if GEISS4PI_GL_CORE
    glBindVertexArray(0);
#endif
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    // Waveform dynamic buffer: vec3 (clipX, clipY, t) per vertex. Line and
    // circle modes draw a triangle-strip ribbon (two vertices per waveform
    // point -- docs/workplan.md#A4), hence the 2x capacity; dots mode uses
    // one vertex per point.
    waveCapacity_ = 2 * kWaveformPoints;
#if GEISS4PI_GL_CORE
    glGenVertexArrays(1, &waveVao_);
    // Dots mode sizes points in the vertex shader (gl_PointSize); on the core
    // profile that requires an explicit enable (always on in GLES2).
    glEnable(GL_PROGRAM_POINT_SIZE);
#endif
    glGenBuffers(1, &waveVbo_);
#if GEISS4PI_GL_CORE
    glBindVertexArray(waveVao_);
#endif
    glBindBuffer(GL_ARRAY_BUFFER, waveVbo_);
    glBufferData(GL_ARRAY_BUFFER, waveCapacity_ * 3 * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
#if GEISS4PI_GL_CORE
    glBindVertexArray(0);
#endif

    // Spectrum texture: a 32x1 single-channel strip sampled by the `spectrum`
    // effect. Using a texture (instead of a uniform float array) sidesteps
    // dynamic-array-indexing portability concerns on older GLES2 drivers.
    // Single-channel format differs by dialect: desktop core profile dropped
    // GL_LUMINANCE (use GL_RED instead); GLES2 core only has GL_LUMINANCE.
    GLenum specFormat = kSpectrumFormat;
    glGenTextures(1, &spectrumTex_);
    glBindTexture(GL_TEXTURE_2D, spectrumTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, specFormat, static_cast<int>(kSpectrumTexSize), 1, 0, specFormat,
                 GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    const std::string& quadVert = useGLES_ ? shaders::kQuadVertES : shaders::kQuadVertCore;
    const std::string& waveVert = useGLES_ ? shaders::kWaveformVertES : shaders::kWaveformVertCore;
    const std::string& waveFrag = useGLES_ ? shaders::kWaveformFragES : shaders::kWaveformFragCore;
    const std::string& presentFrag = useGLES_ ? shaders::kPresentFragES : shaders::kPresentFragCore;
    const std::string& solidFrag = useGLES_ ? shaders::kSolidFragES : shaders::kSolidFragCore;

    effectPrograms_[static_cast<int>(EffectType::WarpFeedback)] = linkProgram(
        quadVert.c_str(), (useGLES_ ? shaders::kWarpFeedbackFragES : shaders::kWarpFeedbackFragCore).c_str(),
        {{0, "aPos"}, {1, "aUv"}});
    effectPrograms_[static_cast<int>(EffectType::Particles)] = linkProgram(
        quadVert.c_str(), (useGLES_ ? shaders::kParticlesFragES : shaders::kParticlesFragCore).c_str(),
        {{0, "aPos"}, {1, "aUv"}});
    effectPrograms_[static_cast<int>(EffectType::Plasma)] = linkProgram(
        quadVert.c_str(), (useGLES_ ? shaders::kPlasmaFragES : shaders::kPlasmaFragCore).c_str(),
        {{0, "aPos"}, {1, "aUv"}});
    effectPrograms_[static_cast<int>(EffectType::Tunnel)] = linkProgram(
        quadVert.c_str(), (useGLES_ ? shaders::kTunnelFragES : shaders::kTunnelFragCore).c_str(),
        {{0, "aPos"}, {1, "aUv"}});
    effectPrograms_[static_cast<int>(EffectType::Spectrum)] = linkProgram(
        quadVert.c_str(), (useGLES_ ? shaders::kSpectrumFragES : shaders::kSpectrumFragCore).c_str(),
        {{0, "aPos"}, {1, "aUv"}});

    meshWarpProgram_ = linkProgram(
        (useGLES_ ? shaders::kMeshVertES : shaders::kMeshVertCore).c_str(),
        shaders::withMeshDisplacement(
            useGLES_ ? shaders::kWarpFeedbackFragES : shaders::kWarpFeedbackFragCore, useGLES_)
            .c_str(),
        {{0, "aPos"}, {1, "aDisp"}});

    presentProgram_ = linkProgram(quadVert.c_str(), presentFrag.c_str(), {{0, "aPos"}, {1, "aUv"}});
    solidProgram_ = linkProgram(quadVert.c_str(), solidFrag.c_str(), {{0, "aPos"}, {1, "aUv"}});
    waveformProgram_ = linkProgram(waveVert.c_str(), waveFrag.c_str(), {{0, "aPosT"}});

    return true;
}

void Renderer::resize(int displayWidth, int displayHeight) {
    displayW_ = displayWidth;
    displayH_ = displayHeight;
    // Present with NEAREST when the upscale is an exact integer factor: at
    // e.g. 960x540 -> 1920x1080 every internal pixel maps to a crisp 2x2
    // block instead of a bilinear blur (docs/workplan.md#A3). Cached here
    // (resize runs once per frame) rather than recomputed in the present
    // pass, and logged only when it flips.
    bool nearest = internalW_ > 0 && internalH_ > 0 && displayW_ > internalW_ &&
                   displayW_ % internalW_ == 0 && displayH_ % internalH_ == 0;
    if (static_cast<int>(nearest) != presentFilterState_) {
        presentFilterState_ = static_cast<int>(nearest);
        if (nearest) {
            std::printf("Present filter: nearest (integer %dx scale)\n", displayW_ / internalW_);
        } else {
            std::printf("Present filter: linear\n");
        }
    }
    presentNearest_ = nearest;
}

void Renderer::drawFullscreenQuad() {
#if GEISS4PI_GL_CORE
    glBindVertexArray(quadVao_);
#endif
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glDrawArrays(GL_TRIANGLES, 0, 6);
#if GEISS4PI_GL_CORE
    glBindVertexArray(0);
#endif
}

void Renderer::setEffectUniforms(unsigned program, const RenderParams& p, float time) {
    glUniform1i(glGetUniformLocation(program, "prevTex"), 0);
    glUniform1i(glGetUniformLocation(program, "spectrumTex"), 1);
    glUniform1f(glGetUniformLocation(program, "time"), time);
    glUniform1f(glGetUniformLocation(program, "zoom"), p.zoom);
    glUniform1f(glGetUniformLocation(program, "rotate"), p.rotate);
    glUniform1f(glGetUniformLocation(program, "swirl"), p.swirl);
    glUniform1f(glGetUniformLocation(program, "wobble"), p.wobble);
    glUniform1f(glGetUniformLocation(program, "wobbleSpeed"), p.wobbleSpeed);
    glUniform1f(glGetUniformLocation(program, "feedback"), p.feedback);
    glUniform1f(glGetUniformLocation(program, "density"), p.density);
    glUniform1i(glGetUniformLocation(program, "mirrorMode"), p.mirror);
    glUniform1i(glGetUniformLocation(program, "paletteIndex"), p.paletteIndex);
    glUniform1f(glGetUniformLocation(program, "paletteCyclePhase"), p.paletteCyclePhase);
    glUniform1f(glGetUniformLocation(program, "bass"), p.bass);
    glUniform1f(glGetUniformLocation(program, "mid"), p.mid);
    glUniform1f(glGetUniformLocation(program, "treble"), p.treble);
    glUniform1f(glGetUniformLocation(program, "energy"), p.energy);
    glUniform1f(glGetUniformLocation(program, "beatImpulse"), p.beatImpulse);
}

void Renderer::renderFrame(const RenderParams& params, const std::vector<float>& waveform,
                            const std::array<float, 32>& spectrumBins, float time) {
    int writeIndex = 1 - currentIndex_;
    unsigned prevTex = texs_[currentIndex_];
    unsigned targetFbo = fbos_[writeIndex];

    // Upload the latest spectrum snapshot (cheap: 32 bytes).
    uint8_t specBytes[kSpectrumTexSize];
    for (size_t i = 0; i < kSpectrumTexSize; ++i) {
        specBytes[i] = static_cast<uint8_t>(std::clamp(spectrumBins[i], 0.f, 1.f) * 255.f);
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, spectrumTex_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<int>(kSpectrumTexSize), 1, kSpectrumFormat,
                     GL_UNSIGNED_BYTE, specBytes);

    // --- Effect pass: writes this frame's base layer into the target FBO. ---
    int effectIdx = std::clamp(params.effect, 0, static_cast<int>(EffectType::Count) - 1);
    // Per-vertex warp equations route warp_feedback through the mesh variant
    // (schema v4c); every other case keeps the plain fullscreen quad.
    bool meshWarp = effectIdx == static_cast<int>(EffectType::WarpFeedback) &&
                    (params.warpDxFrom || params.warpDyFrom || params.warpDxTo || params.warpDyTo);
    unsigned effectProgram = meshWarp ? meshWarpProgram_ : effectPrograms_[effectIdx];

    glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
    glViewport(0, 0, internalW_, internalH_);
    glDisable(GL_BLEND);
    glUseProgram(effectProgram);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, prevTex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, spectrumTex_);
    setEffectUniforms(effectProgram, params, time);
    if (meshWarp) {
        drawWarpMesh(params);
    } else {
        drawFullscreenQuad();
    }

    // --- Seed pass: draw the audio waveform additively on top (unless disabled). ---
    if (params.waveformMode != 3) { // 3 == "none"
        size_t n = waveform.size();
        size_t stride = std::max<size_t>(1, n / kWaveformPoints);
        std::vector<float> verts;
        verts.reserve(kWaveformPoints * 3);
        size_t count = 0;
        for (size_t i = 0; i + stride <= n && count < kWaveformPoints; i += stride, ++count) {
            float t = static_cast<float>(count) / static_cast<float>(kWaveformPoints - 1);
            float x, y;
            if (params.waveformMode == 1) { // circle
                float ang = t * 2.f * 3.14159265f;
                float radius = 0.3f + waveform[i] * params.waveformAmplitude;
                x = std::cos(ang) * radius;
                y = std::sin(ang) * radius;
            } else { // line or dots
                x = t * 2.f - 1.f;
                y = waveform[i] * params.waveformAmplitude;
            }
            verts.push_back(x);
            verts.push_back(y);
            verts.push_back(t);
        }

        // Line/circle modes extrude the point list into a triangle-strip
        // ribbon: glLineWidth silently degrades to 1px hairlines on drivers
        // without wide-line support (GLES2 only guarantees width 1; the Pi's
        // vc4 among them -- docs/workplan.md#A4). Two vertices per point,
        // offset along the segment normal by half the thickness; the x
        // offset is scaled by internalH_/internalW_ so thickness stays
        // isotropic in pixels despite the asymmetric clip-to-pixel mapping.
        bool ribbon = params.waveformMode != 2;
        std::vector<float> ribbonVerts;
        if (ribbon && count >= 2) {
            float hw = std::max(1.f, params.waveformThickness) * (2.f / static_cast<float>(internalH_)) * 0.5f;
            float aspect = static_cast<float>(internalH_) / static_cast<float>(internalW_);
            ribbonVerts.reserve(count * 6);
            float dirX = 1.f, dirY = 0.f; // reused for degenerate/last segments
            for (size_t i = 0; i < count; ++i) {
                float px = verts[i * 3], py = verts[i * 3 + 1], pt = verts[i * 3 + 2];
                if (i + 1 < count) {
                    float dx = verts[(i + 1) * 3] - px;
                    float dy = verts[(i + 1) * 3 + 1] - py;
                    float len = std::sqrt(dx * dx + dy * dy);
                    if (len > 1e-6f) {
                        dirX = dx / len;
                        dirY = dy / len;
                    }
                }
                float offX = -dirY * hw * aspect;
                float offY = dirX * hw;
                ribbonVerts.push_back(px + offX);
                ribbonVerts.push_back(py + offY);
                ribbonVerts.push_back(pt);
                ribbonVerts.push_back(px - offX);
                ribbonVerts.push_back(py - offY);
                ribbonVerts.push_back(pt);
            }
        }
        const std::vector<float>& upload = ribbon ? ribbonVerts : verts;
        int drawCount = static_cast<int>(upload.size() / 3);

        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE); // additive
        glUseProgram(waveformProgram_);
        glUniform1i(glGetUniformLocation(waveformProgram_, "paletteIndex"), params.paletteIndex);
        glUniform1f(glGetUniformLocation(waveformProgram_, "paletteCyclePhase"), params.paletteCyclePhase);
        glUniform1f(glGetUniformLocation(waveformProgram_, "brightness"), params.waveformBrightness);
        glUniform1f(glGetUniformLocation(waveformProgram_, "pointSize"),
                    std::max(2.f, params.waveformThickness * 2.f));
#if GEISS4PI_GL_CORE
        glBindVertexArray(waveVao_);
#endif
        glBindBuffer(GL_ARRAY_BUFFER, waveVbo_);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
        if (drawCount > 0) {
            glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<long>(upload.size() * sizeof(float)),
                            upload.data());
            glDrawArrays(ribbon ? GL_TRIANGLE_STRIP : GL_POINTS, 0, drawCount);
        }
#if GEISS4PI_GL_CORE
        glBindVertexArray(0);
#endif
    }

    // --- Overlay pass: bursts/chasers into the same feedback FBO, so the
    // warp smears them into trails on subsequent frames. Also runs while
    // disabled if burst particles from a previous preset are still alive.
    if (params.burstEnabled || params.chasersEnabled || !burstPool_.empty()) {
        drawOverlays(params, time);
    }

    glDisable(GL_BLEND);
    currentIndex_ = writeIndex;

    // --- Present pass: blit the frame we just wrote to the default framebuffer. ---
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, displayW_, displayH_);
    glUseProgram(presentProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texs_[currentIndex_]);
    // The restore to LINEAR is mandatory: this same texture is sampled by the
    // next frame's warp pass, which relies on bilinear filtering.
    if (presentNearest_) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glUniform1i(glGetUniformLocation(presentProgram_, "tex"), 0);
    drawFullscreenQuad();
    if (presentNearest_) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    // --- Beat flash: additive fullscreen white quad, drawn straight to the
    // display *after* the present blit, deliberately outside the feedback
    // FBO. Drawing it into the feedback texture (as before) meant every
    // flash got permanently baked into the persistent trail buffer and kept
    // being re-added on every subsequent beat, decaying only via each
    // preset's `feedback` factor -- on real, steady-beat music (much more
    // frequent/regular beats than our synthetic test tone) that accumulated
    // faster than it decayed and clipped large parts of the screen to solid
    // white. Rendering it post-present makes it a genuine one-frame pulse
    // with no effect on future frames' feedback trail.
    if (params.flash > 0.001f) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glUseProgram(solidProgram_);
        glUniform3f(glGetUniformLocation(solidProgram_, "color"), params.flash, params.flash, params.flash);
        drawFullscreenQuad();
        glDisable(GL_BLEND);
    }
}

void Renderer::drawWarpMesh(const RenderParams& params) {
    ExprContext ctx;
    ctx.time = params.exprTime;
    ctx.dt = params.exprDt;
    ctx.bass = params.bass;
    ctx.mid = params.mid;
    ctx.treb = params.treble;
    ctx.energy = params.energy;
    ctx.beat = params.beatImpulse;
    ctx.bpm = params.bpm;

    float blend = params.warpEqBlend;
    auto evalPair = [&ctx, blend](const std::shared_ptr<const Expression>& fromEq,
                                  const std::shared_ptr<const Expression>& toEq) {
        float f = fromEq ? fromEq->eval(ctx) : 0.f;
        float t = toEq ? toEq->eval(ctx) : 0.f;
        return f + (t - f) * blend;
    };

    for (int gy = 0; gy < kMeshVertsY; ++gy) {
        for (int gx = 0; gx < kMeshVertsX; ++gx) {
            ctx.x = static_cast<float>(gx) / kMeshQuadsX;
            ctx.y = static_cast<float>(gy) / kMeshQuadsY;
            float cx = ctx.x - 0.5f, cy = ctx.y - 0.5f;
            // rad normalized like MilkDrop: 0 at the center, 1 at the corners.
            ctx.rad = std::sqrt(cx * cx + cy * cy) * 1.41421356f;
            ctx.ang = std::atan2(cy, cx);
            size_t i = (static_cast<size_t>(gy) * kMeshVertsX + gx) * 4;
            meshVerts_[i + 2] = evalPair(params.warpDxFrom, params.warpDxTo);
            meshVerts_[i + 3] = evalPair(params.warpDyFrom, params.warpDyTo);
        }
    }

#if GEISS4PI_GL_CORE
    glBindVertexArray(meshVao_);
#endif
    glBindBuffer(GL_ARRAY_BUFFER, meshVbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<long>(meshVerts_.size() * sizeof(float)),
                    meshVerts_.data());
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, meshIbo_);
    glDrawElements(GL_TRIANGLES, meshIndexCount_, GL_UNSIGNED_SHORT, nullptr);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
#if GEISS4PI_GL_CORE
    glBindVertexArray(0);
#endif
}

void Renderer::drawOverlays(const RenderParams& params, float time) {
    constexpr size_t kBurstPoolCap = 256;
    constexpr float kBurstLife = 1.2f;
    constexpr float kSpawnThreshold = 0.6f;  // beatImpulse gate
    constexpr float kSpawnMinInterval = 0.15f;
    constexpr float kTau = 6.28318530718f;

    // dt from the render clock (clamped so a stall doesn't teleport particles).
    float dt = lastOverlayTime_ >= 0.f ? std::clamp(time - lastOverlayTime_, 0.f, 0.1f) : 0.f;
    lastOverlayTime_ = time;

    // Clip space spans 2 units over internalW_ x internalH_ pixels: scale all
    // x coordinates by aspect so circles stay circular in pixels.
    float aspect = static_cast<float>(internalH_) / static_cast<float>(internalW_);

    // Advance and cull the pool (runs even when bursts are disabled, so
    // leftovers from a previous preset fly out and die naturally).
    for (auto& bp : burstPool_) {
        bp.x += bp.vx * dt;
        bp.y += bp.vy * dt;
        bp.age += dt;
    }
    burstPool_.erase(std::remove_if(burstPool_.begin(), burstPool_.end(),
                                    [](const BurstParticle& bp) { return bp.age > kBurstLife; }),
                     burstPool_.end());

    // Spawn a radial burst on strong beats, rate-limited.
    if (params.burstEnabled && params.beatImpulse > kSpawnThreshold &&
        time - lastBurstSpawn_ >= kSpawnMinInterval) {
        lastBurstSpawn_ = time;
        int count = std::clamp(params.burstCount, 1, static_cast<int>(kBurstPoolCap));
        float speed = params.burstSpeed * (0.6f + 0.8f * params.beatImpulse);
        float spin = static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX) * kTau;
        for (int i = 0; i < count && burstPool_.size() < kBurstPoolCap; ++i) {
            float ang = spin + kTau * static_cast<float>(i) / static_cast<float>(count);
            BurstParticle bp;
            bp.x = 0.f;
            bp.y = 0.f;
            bp.vx = std::cos(ang) * speed * aspect;
            bp.vy = std::sin(ang) * speed;
            bp.age = 0.f;
            bp.hue = std::fmod(time * 0.1f, 1.f) + static_cast<float>(i) * 0.02f;
            burstPool_.push_back(bp);
        }
    }

    // Build one (x, y, t) point list for both overlays; t picks the palette
    // color in the shared waveform program.
    std::vector<float> pts;
    pts.reserve((burstPool_.size() + 64) * 3);
    for (const auto& bp : burstPool_) {
        pts.push_back(bp.x);
        pts.push_back(bp.y);
        pts.push_back(bp.hue);
    }
    if (params.chasersEnabled) {
        int n = std::clamp(params.chaserCount, 1, 64);
        float radius = params.chaserRadius * (1.f + 0.35f * params.mid);
        // Half a revolution per beat; fall back to 120 BPM until the
        // analyzer's estimate settles, so the ring never sits still.
        float bpm = params.bpm > 1.f ? params.bpm : 120.f;
        float base = time * (bpm / 60.f) * 0.5f * kTau;
        for (int i = 0; i < n; ++i) {
            float ang = base + kTau * static_cast<float>(i) / static_cast<float>(n);
            pts.push_back(std::cos(ang) * radius * aspect);
            pts.push_back(std::sin(ang) * radius);
            pts.push_back(static_cast<float>(i) / static_cast<float>(n));
        }
    }
    if (pts.empty()) return;

    // No fade-out needed: the warp feedback decays the trails on its own.
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glUseProgram(waveformProgram_);
    glUniform1i(glGetUniformLocation(waveformProgram_, "paletteIndex"), params.paletteIndex);
    glUniform1f(glGetUniformLocation(waveformProgram_, "paletteCyclePhase"), params.paletteCyclePhase);
    glUniform1f(glGetUniformLocation(waveformProgram_, "brightness"), 1.f);
    glUniform1f(glGetUniformLocation(waveformProgram_, "pointSize"),
                std::max(2.f, static_cast<float>(internalH_) / 180.f));
#if GEISS4PI_GL_CORE
    glBindVertexArray(waveVao_);
#endif
    glBindBuffer(GL_ARRAY_BUFFER, waveVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
    size_t maxVerts = waveCapacity_;
    size_t drawCount = std::min(pts.size() / 3, maxVerts);
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<long>(drawCount * 3 * sizeof(float)), pts.data());
    glDrawArrays(GL_POINTS, 0, static_cast<int>(drawCount));
#if GEISS4PI_GL_CORE
    glBindVertexArray(0);
#endif
}

void Renderer::shutdown() {
    // Process exit reclaims all GL resources; explicit teardown is intentionally
    // omitted for this MVP (revisit if the renderer needs to be reinitialized
    // without a process restart, e.g. for resolution-fallback in Phase 1).
}

} // namespace geiss4pi
