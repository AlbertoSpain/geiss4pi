#include "gfx/Renderer.h"
#include "gfx/GlHeaders.h"
#include "gfx/Shaders.h"

#include <algorithm>
#include <array>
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
constexpr GLenum kFboFormat = GL_RGBA;
constexpr GLenum kFboType = GL_UNSIGNED_BYTE;
constexpr GLenum kSpectrumFormat = GL_RED;      // GL_LUMINANCE was removed from core
#else
// RGB565 on the Pi: half the SDRAM traffic of RGBA8888 through the feedback
// loop, the busiest read+write path -- the GPU and CPU share one memory bus
// and the loser of that contention is the Bluetooth audio chain (see
// image/README.md#troubleshooting). Guaranteed color-renderable in GLES2.
// Destination alpha is never used (all blending here is GL_ONE/GL_ONE), and
// decayColor() dithers +-0.5 LSB so trails still decay to true black through
// the coarser quantization (Shaders.h kDecayFn).
constexpr GLenum kFboInternalFormat = GL_RGB;   // GLES2 core: format == internalformat
constexpr GLenum kFboFormat = GL_RGB;
constexpr GLenum kFboType = GL_UNSIGNED_SHORT_5_6_5;
constexpr GLenum kSpectrumFormat = GL_LUMINANCE; // GLES2 core has no GL_RED
#endif

// Replaces the bound VBO's whole storage instead of glBufferSubData'ing into
// it: on vc4, partially updating a buffer that queued draws still read makes
// the driver flush the frame so far (an extra store + reload of the entire
// render target) and block the CPU until the GPU is done with it.
void uploadWaveVerts(const std::vector<float>& verts) {
    glBufferData(GL_ARRAY_BUFFER, static_cast<long>(verts.size() * sizeof(float)), verts.data(),
                 GL_STREAM_DRAW);
}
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
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, w, h, 0, kFboFormat, kFboType, nullptr);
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

void Renderer::clearFeedback() {
    for (unsigned fbo : fbos_) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, internalW_, internalH_);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

// Drivers finish compiling a program when it's first drawn with, which on a
// scene change means a visible hitch right on the beat. Draw one frame with
// every effect and waveform type up front instead.
void Renderer::warmUp() {
    RenderParams params;
    params.waveformThickness = 1.f;
    std::vector<float> silence(kWaveformPoints, 0.f);
    std::array<float, 32> spectrum{};
    for (int effect = 0; effect < static_cast<int>(EffectType::Count); ++effect) {
        params.effect = effect;
        params.waveformMode = effect % 3; // line, circle, dots
        renderFrame(params, silence, spectrum, 0.f);
    }
    params.effect = static_cast<int>(EffectType::WarpFeedback);
    params.warpDxTo = Expression::compile("0");
    renderFrame(params, silence, spectrum, 0.f);
    glFinish();
    clearFeedback();
    currentIndex_ = 0;
}

void Renderer::setInternalResolution(int internalWidth, int internalHeight) {
    if (internalWidth == internalW_ && internalHeight == internalH_) return;
    glDeleteFramebuffers(2, fbos_);
    glDeleteTextures(2, texs_);
    internalW_ = internalWidth;
    internalH_ = internalHeight;
    createFbo(fbos_[0], texs_[0], internalW_, internalH_);
    createFbo(fbos_[1], texs_[1], internalW_, internalH_);
    clearFeedback();
    currentIndex_ = 0;
    presentFilterState_ = -1; // re-log the new internal -> display mapping
}

bool Renderer::init(int internalWidth, int internalHeight, bool useGLES) {
    useGLES_ = useGLES;
    internalW_ = internalWidth;
    internalH_ = internalHeight;

    createFbo(fbos_[0], texs_[0], internalW_, internalH_);
    createFbo(fbos_[1], texs_[1], internalW_, internalH_);

    clearFeedback();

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
    // point -- docs/workplan.md#A4); dots mode uses
    // one vertex per point. The overlay pass shares this buffer. Storage is
    // (re)specified by uploadWaveVerts() on every use.
#if GEISS4PI_GL_CORE
    glGenVertexArrays(1, &waveVao_);
    // Dots mode sizes points in the vertex shader (gl_PointSize); on the core
    // profile that requires an explicit enable (always on in GLES2).
    glEnable(GL_PROGRAM_POINT_SIZE);
#endif
    glGenBuffers(1, &waveVbo_);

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

    const std::string& meshVert = useGLES_ ? shaders::kMeshVertES : shaders::kMeshVertCore;
    const std::string& presentVert = useGLES_ ? shaders::kPresentVertES : shaders::kPresentVertCore;
    const std::string& waveVert = useGLES_ ? shaders::kWaveformVertES : shaders::kWaveformVertCore;
    const std::string& waveFrag = useGLES_ ? shaders::kWaveformFragES : shaders::kWaveformFragCore;
    const std::string& presentFrag = useGLES_ ? shaders::kPresentFragES : shaders::kPresentFragCore;

    effectPrograms_[static_cast<int>(EffectType::WarpFeedback)] = linkProgram(
        meshVert.c_str(), (useGLES_ ? shaders::kWarpFeedbackFragES : shaders::kWarpFeedbackFragCore).c_str(),
        {{0, "aPos"}, {1, "aDisp"}});
    effectPrograms_[static_cast<int>(EffectType::Particles)] = linkProgram(
        meshVert.c_str(), (useGLES_ ? shaders::kParticlesFragES : shaders::kParticlesFragCore).c_str(),
        {{0, "aPos"}, {1, "aDisp"}});
    effectPrograms_[static_cast<int>(EffectType::Plasma)] = linkProgram(
        meshVert.c_str(), (useGLES_ ? shaders::kPlasmaFragES : shaders::kPlasmaFragCore).c_str(),
        {{0, "aPos"}, {1, "aDisp"}});
    effectPrograms_[static_cast<int>(EffectType::Tunnel)] = linkProgram(
        meshVert.c_str(), (useGLES_ ? shaders::kTunnelFragES : shaders::kTunnelFragCore).c_str(),
        {{0, "aPos"}, {1, "aDisp"}});
    effectPrograms_[static_cast<int>(EffectType::Spectrum)] = linkProgram(
        meshVert.c_str(), (useGLES_ ? shaders::kSpectrumFragES : shaders::kSpectrumFragCore).c_str(),
        {{0, "aPos"}, {1, "aDisp"}});

    meshWarpProgram_ = linkProgram(
        meshVert.c_str(),
        shaders::withMeshDisplacement(
            useGLES_ ? shaders::kWarpFeedbackFragES : shaders::kWarpFeedbackFragCore, useGLES_)
            .c_str(),
        {{0, "aPos"}, {1, "aDisp"}});

    presentProgram_ = linkProgram(presentVert.c_str(), presentFrag.c_str(), {{0, "aPos"}, {1, "aUv"}});
    waveformProgram_ = linkProgram(waveVert.c_str(), waveFrag.c_str(), {{0, "aPosT"}});

    for (int i = 0; i < static_cast<int>(EffectType::Count); ++i) {
        effectUniforms_[i] = cacheEffectUniforms(effectPrograms_[i]);
    }
    meshWarpUniforms_ = cacheEffectUniforms(meshWarpProgram_);
    waveUniforms_.paletteIndex = glGetUniformLocation(waveformProgram_, "paletteIndex");
    waveUniforms_.paletteCyclePhase = glGetUniformLocation(waveformProgram_, "paletteCyclePhase");
    waveUniforms_.brightness = glGetUniformLocation(waveformProgram_, "brightness");
    waveUniforms_.pointSize = glGetUniformLocation(waveformProgram_, "pointSize");
    waveUniforms_.lift = glGetUniformLocation(waveformProgram_, "waveLift");
    presentTexLoc_ = glGetUniformLocation(presentProgram_, "tex");
    presentFlashLoc_ = glGetUniformLocation(presentProgram_, "flash");
    presentPunchLoc_ = glGetUniformLocation(presentProgram_, "punch");
    presentGainLoc_ = glGetUniformLocation(presentProgram_, "gain");

    warmUp();
    return true;
}

void Renderer::resize(int displayWidth, int displayHeight) {
    displayW_ = displayWidth;
    displayH_ = displayHeight;
    // Present is always bilinear, even at exact integer upscale factors. An
    // earlier revision picked NEAREST there for a "pixel-sharp" 2x/3x blit,
    // but for this content (smooth glows and trails) sharp pixel blocks read
    // as low quality while a soft bilinear blur reads as intentional -- which
    // is what makes dropping the internal resolution on the Pi acceptable.
    if (presentFilterState_ != 1) {
        presentFilterState_ = 1;
        std::printf("Present filter: linear (%dx%d -> %dx%d)\n", internalW_, internalH_, displayW_,
                    displayH_);
    }
}

// The clear is not cosmetic: every pass started here overwrites the whole
// target, but a tile-based GPU (the Pi's vc4) can't know that and would first
// read the old contents back from SDRAM into its tile buffer. Clearing skips
// that full-frame read on the memory bus the audio chain shares.
void Renderer::beginFullscreenPass(unsigned fbo, int w, int h) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, w, h);
    glDisable(GL_BLEND);
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);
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

Renderer::EffectUniforms Renderer::cacheEffectUniforms(unsigned program) {
    EffectUniforms u;
    u.prevTex = glGetUniformLocation(program, "prevTex");
    u.spectrumTex = glGetUniformLocation(program, "spectrumTex");
    u.time = glGetUniformLocation(program, "time");
    u.zoom = glGetUniformLocation(program, "zoom");
    u.rotate = glGetUniformLocation(program, "rotate");
    u.swirl = glGetUniformLocation(program, "swirl");
    u.wobble = glGetUniformLocation(program, "wobble");
    u.wobbleSpeed = glGetUniformLocation(program, "wobbleSpeed");
    u.feedback = glGetUniformLocation(program, "feedback");
    u.density = glGetUniformLocation(program, "density");
    u.mirrorMode = glGetUniformLocation(program, "mirrorMode");
    u.paletteIndex = glGetUniformLocation(program, "paletteIndex");
    u.paletteCyclePhase = glGetUniformLocation(program, "paletteCyclePhase");
    u.bass = glGetUniformLocation(program, "bass");
    u.mid = glGetUniformLocation(program, "mid");
    u.treble = glGetUniformLocation(program, "treble");
    u.energy = glGetUniformLocation(program, "energy");
    u.beatImpulse = glGetUniformLocation(program, "beatImpulse");
    u.journeyCtr = glGetUniformLocation(program, "journeyCtr");
    u.fbDitherLsb = glGetUniformLocation(program, "fbDitherLsb");
    u.fbQuantEmu = glGetUniformLocation(program, "fbQuantEmu");
    u.ambTime = glGetUniformLocation(program, "ambTime");
    u.ambLevel = glGetUniformLocation(program, "ambLevel");
    u.ambPalette = glGetUniformLocation(program, "ambPalette");
    u.ambPhase = glGetUniformLocation(program, "ambPhase");
    u.ambMirror = glGetUniformLocation(program, "ambMirror");
    return u;
}

void Renderer::setEffectUniforms(const EffectUniforms& u, const RenderParams& p, float time) {
    glUniform1i(u.prevTex, 0);
    glUniform1i(u.spectrumTex, 1);
    glUniform1f(u.time, time);
    glUniform1f(u.zoom, p.zoom);
    glUniform1f(u.rotate, p.rotate);
    glUniform1f(u.swirl, p.swirl);
    glUniform1f(u.wobble, p.wobble);
    glUniform1f(u.wobbleSpeed, p.wobbleSpeed);
    glUniform1f(u.feedback, p.feedback);
    glUniform1f(u.density, p.density);
    glUniform1i(u.mirrorMode, p.mirror);
    glUniform1i(u.paletteIndex, p.paletteIndex);
    glUniform1f(u.paletteCyclePhase, p.paletteCyclePhase);
    glUniform1f(u.bass, p.bass);
    glUniform1f(u.mid, p.mid);
    glUniform1f(u.treble, p.treble);
    glUniform1f(u.energy, p.energy);
    glUniform1f(u.beatImpulse, p.beatImpulse);
    glUniform1f(u.ambTime, time);
    glUniform1f(u.ambLevel, p.ambient);
    glUniform1i(u.ambPalette, p.paletteIndex);
    glUniform1f(u.ambPhase, p.paletteCyclePhase);
    glUniform1i(u.ambMirror, p.mirror);
    // The journey center is a per-frame constant (a function of `time` only):
    // evaluated here once instead of per pixel in the shader. Must stay
    // formula-identical to the old GLSL journeyCenter() in Shaders.h.
    float ctrX = 0.5f + (std::sin(time * 0.13f) + 0.5f * std::sin(time * 0.047f)) * 0.06f;
    float ctrY = 0.5f + (std::cos(time * 0.17f) + 0.5f * std::cos(time * 0.059f)) * 0.06f;
    glUniform2f(u.journeyCtr, ctrX, ctrY);
#if GEISS4PI_GL_CORE
    // FBOs are RGBA8 here; dither off. GEISS4PI_DITHER565=1 previews the
    // Pi's RGB565 storage (banding + noise) for --screenshot verification.
    static const bool emu565 = std::getenv("GEISS4PI_DITHER565") != nullptr;
    if (emu565) {
        glUniform3f(u.fbDitherLsb, 1.f / 31.f, 1.f / 63.f, 1.f / 31.f);
        glUniform1f(u.fbQuantEmu, 1.f);
    } else {
        glUniform3f(u.fbDitherLsb, 0.f, 0.f, 0.f);
        glUniform1f(u.fbQuantEmu, 0.f);
    }
#else
    // RGB565 FBOs (see kFboType): the hardware write quantizes, no emulation.
    glUniform3f(u.fbDitherLsb, 1.f / 31.f, 1.f / 63.f, 1.f / 31.f);
    glUniform1f(u.fbQuantEmu, 0.f);
#endif
}

void Renderer::renderFrame(const RenderParams& params, const std::vector<float>& waveform,
                            const std::array<float, 32>& spectrumBins, float time) {
    int writeIndex = 1 - currentIndex_;
    unsigned prevTex = texs_[currentIndex_];
    unsigned targetFbo = fbos_[writeIndex];

    int effectIdx = std::clamp(params.effect, 0, static_cast<int>(EffectType::Count) - 1);

    // Upload the latest spectrum snapshot (only the spectrum effect samples it).
    if (effectIdx == static_cast<int>(EffectType::Spectrum)) {
        uint8_t specBytes[kSpectrumTexSize];
        for (size_t i = 0; i < kSpectrumTexSize; ++i) {
            specBytes[i] = static_cast<uint8_t>(std::clamp(spectrumBins[i], 0.f, 1.f) * 255.f);
        }
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, spectrumTex_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<int>(kSpectrumTexSize), 1, kSpectrumFormat,
                         GL_UNSIGNED_BYTE, specBytes);
    }

    // --- Effect pass: writes this frame's base layer into the target FBO. ---
    // Per-vertex warp equations route warp_feedback through the mesh variant
    // (schema v4c); the other programs ignore the mesh's displacements.
    bool meshWarp = effectIdx == static_cast<int>(EffectType::WarpFeedback) &&
                    (params.warpDxFrom || params.warpDyFrom || params.warpDxTo || params.warpDyTo);
    unsigned effectProgram = meshWarp ? meshWarpProgram_ : effectPrograms_[effectIdx];

    beginFullscreenPass(targetFbo, internalW_, internalH_);
    glUseProgram(effectProgram);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, prevTex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, spectrumTex_);
    setEffectUniforms(meshWarp ? meshWarpUniforms_ : effectUniforms_[effectIdx], params, time);
    if (meshWarp) updateWarpMesh(params);
    drawMesh();

    // --- Seed pass: draw the audio waveform additively on top (unless disabled). ---
    if (params.waveformMode != 3) { // 3 == "none"
        size_t n = waveform.size();
        size_t stride = std::max<size_t>(1, n / kWaveformPoints);
        std::vector<float>& verts = waveVertsScratch_;
        verts.clear();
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
            // Wave-tunnel scale (preset waveform.scale): new waves spawn
            // small at the center; the feedback zoom runs the old ones
            // outward toward the viewer.
            x *= params.waveformScale;
            y *= params.waveformScale;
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
        std::vector<float>& ribbonVerts = ribbonScratch_;
        ribbonVerts.clear();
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
        glUniform1i(waveUniforms_.paletteIndex, params.paletteIndex);
        // Over a filled background (plasma, tunnel) the wave would share its
        // colors and vanish: take them from the other side of the palette.
        bool filled = effectIdx == static_cast<int>(EffectType::Plasma) ||
                      effectIdx == static_cast<int>(EffectType::Tunnel);
        glUniform1f(waveUniforms_.paletteCyclePhase, params.paletteCyclePhase + (filled ? 0.5f : 0.f));
        glUniform1f(waveUniforms_.lift, filled ? 0.2f : 0.12f);
        // Dots overlap their neighbors and add up, so each one is dimmer.
        glUniform1f(waveUniforms_.brightness,
                    params.waveformBrightness * (params.waveformMode == 2 ? 0.45f : 1.f));
        glUniform1f(waveUniforms_.pointSize, std::max(2.f, params.waveformThickness * 2.f));
#if GEISS4PI_GL_CORE
        glBindVertexArray(waveVao_);
#endif
        glBindBuffer(GL_ARRAY_BUFFER, waveVbo_);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
        if (drawCount > 0) {
            uploadWaveVerts(upload);
            glDrawArrays(ribbon ? GL_TRIANGLE_STRIP : GL_POINTS, 0, drawCount);
        }
#if GEISS4PI_GL_CORE
        glBindVertexArray(0);
#endif
    }

    // --- Overlay pass: bursts/chasers/comets/grid/starfield into the same
    // feedback FBO, so the warp smears them into trails on subsequent frames.
    // Also runs while disabled if burst particles from a previous preset are
    // still alive.
    if (params.burstEnabled || params.chasersEnabled || params.cometsEnabled ||
        params.gridEnabled || params.starfieldEnabled || !burstPool_.empty()) {
        drawOverlays(params, time);
    }

    currentIndex_ = writeIndex;

    // --- Present pass: blit the frame we just wrote to the default framebuffer,
    // adding the beat flash. The flash deliberately lives here, outside the
    // feedback FBO: baked into the persistent trail buffer (as before) it was
    // re-added on every beat, decaying only via each preset's `feedback`
    // factor -- on real, steady-beat music that accumulated faster than it
    // decayed and clipped large parts of the screen to solid white. Applied at
    // present it is a genuine one-frame pulse with no effect on future frames'
    // feedback trail.
    beginFullscreenPass(0, displayW_, displayH_);
    glUseProgram(presentProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texs_[currentIndex_]);
    glUniform1i(presentTexLoc_, 0);
    glUniform1f(presentFlashLoc_, params.flash);
    glUniform1f(presentPunchLoc_, params.punch);
    glUniform1f(presentGainLoc_, brightness_);
    drawFullscreenQuad();
}

void Renderer::updateWarpMesh(const RenderParams& params) {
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

    // Whole-buffer upload for the same reason as uploadWaveVerts().
    glBindBuffer(GL_ARRAY_BUFFER, meshVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<long>(meshVerts_.size() * sizeof(float)),
                 meshVerts_.data(), GL_STREAM_DRAW);
}

void Renderer::drawMesh() {
#if GEISS4PI_GL_CORE
    glBindVertexArray(meshVao_);
#endif
    glBindBuffer(GL_ARRAY_BUFFER, meshVbo_);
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

    // --- Comets: thin bright heads carried by the same outward journey flow
    // as the smoke -- born near the center, drifting radially out on a gentle
    // spiral; the warp feedback draws their tails for free. (They used to
    // cruise across the screen on random curving paths, which read as
    // foreign bodies fighting the expansion rather than riding it.)
    auto frand = [] { return static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX); };
    if (params.cometsEnabled) {
        size_t want = static_cast<size_t>(std::clamp(params.cometCount, 1, 16));
        auto spawnComet = [&]() {
            Comet c;
            float ang = frand() * 2.f * 3.14159265f;
            float r = 0.05f + frand() * 0.15f;
            c.x = std::cos(ang) * r * aspect;
            c.y = std::sin(ang) * r;
            c.heading = ang; // radially outward, like everything else
            c.turn = (frand() - 0.5f) * 0.25f; // gentle spiral drift, rad/s
            c.hue = frand();
            return c;
        };
        while (comets_.size() < want) comets_.push_back(spawnComet());
        if (comets_.size() > want) comets_.resize(want);
        float speed = params.cometSpeed * (0.7f + 0.6f * params.energy);
        for (auto& c : comets_) {
            c.heading += c.turn * dt;
            c.x += std::cos(c.heading) * speed * dt * aspect;
            c.y += std::sin(c.heading) * speed * dt;
            if (c.x < -1.15f || c.x > 1.15f || c.y < -1.15f || c.y > 1.15f) c = spawnComet();
        }
    }

    // --- Starfield: perspective fly-through (the "journey" look). Stars
    // advance toward the viewer; screen position is x/z so they accelerate
    // outward as they pass, and the warp streaks them into light-speed lines.
    if (params.starfieldEnabled) {
        size_t want = static_cast<size_t>(std::clamp(params.starCount, 1, 256));
        auto spawnStar = [&](bool anywhere) {
            Star s;
            s.x = (frand() - 0.5f) * 1.6f;
            s.y = (frand() - 0.5f) * 1.6f;
            s.z = anywhere ? 0.15f + frand() * 0.85f : 1.f;
            s.prevPx = (s.x / s.z) * aspect;
            s.prevPy = s.y / s.z;
            return s;
        };
        // Initial fill spreads stars across all depths so the field starts
        // full instead of arriving as a single wave.
        while (stars_.size() < want) stars_.push_back(spawnStar(true));
        if (stars_.size() > want) stars_.resize(want);
        // Baseline high enough that the journey clearly advances even in
        // quiet passages; energy/beats push it toward light-speed.
        float speed = params.starSpeed * (0.55f + 0.7f * params.energy + 0.5f * params.beatImpulse);
        for (auto& s : stars_) {
            s.z -= speed * dt * s.z; // constant perceived (angular) speed
            float px = s.x / s.z, py = s.y / s.z;
            if (s.z < 0.08f || px < -1.3f || px > 1.3f || py < -1.3f || py > 1.3f) {
                s = spawnStar(false);
            }
        }
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    glUseProgram(waveformProgram_);
    glUniform1i(waveUniforms_.paletteIndex, params.paletteIndex);
    glUniform1f(waveUniforms_.lift, 0.f);
    glUniform1f(waveUniforms_.paletteCyclePhase, params.paletteCyclePhase);
#if GEISS4PI_GL_CORE
    glBindVertexArray(waveVao_);
#endif
    glBindBuffer(GL_ARRAY_BUFFER, waveVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void*)0);
    float basePointSize = std::max(2.f, static_cast<float>(internalH_) / 180.f);

    // Point groups need separate brightness/size uniforms (the shared waveform
    // program has per-draw, not per-vertex, size/brightness), but all their
    // vertices accumulate in `pts` and go up in a single upload.
    std::vector<float>& pts = overlayPtsScratch_;
    pts.clear();
    struct PointGroup {
        int first, count;
        float brightness, pointSize;
    };
    std::array<PointGroup, 6> groups;
    size_t groupCount = 0;
    int groupFirst = 0;
    // Closes the group made of everything appended since the previous call.
    auto endGroup = [&](float brightness, float pointSize) {
        int end = static_cast<int>(pts.size() / 3);
        if (end > groupFirst) groups[groupCount++] = {groupFirst, end - groupFirst, brightness, pointSize};
        groupFirst = end;
    };

    // Main bright group: bursts + chasers, as (x, y, t) with t picking the
    // palette color.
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
    endGroup(1.f, basePointSize);

    // Comet heads get their own draw at a smaller size: a single thin point
    // whose trail smears into a fine filament, instead of the fat doubled
    // head that used to dominate low internal resolutions.
    if (params.cometsEnabled && !comets_.empty()) {
        for (const auto& c : comets_) {
            pts.push_back(c.x);
            pts.push_back(c.y);
            pts.push_back(c.hue);
        }
        endGroup(0.85f, std::max(1.f, basePointSize * 0.6f));
    }

    // Starfield in three depth bands: nearer stars bigger and brighter --
    // per-draw uniforms are the only size/brightness lever we have.
    if (params.starfieldEnabled && !stars_.empty()) {
        // (farPts/nearPts, not far/near: those are macros on Windows.)
        std::vector<float>&farPts = farPtsScratch_, &midPts = midPtsScratch_, &nearPts = nearPtsScratch_;
        farPts.clear();
        midPts.clear();
        nearPts.clear();
        for (size_t i = 0; i < stars_.size(); ++i) {
            Star& s = stars_[i];
            float px = (s.x / s.z) * aspect;
            float py = s.y / s.z;
            float hue = static_cast<float>(i) / static_cast<float>(stars_.size());
            std::vector<float>& band = s.z > 0.6f ? farPts : (s.z > 0.3f ? midPts : nearPts);
            // Three points bridging last frame's position keep fast stars a
            // continuous streak.
            for (int k = 0; k < 3; ++k) {
                float f = static_cast<float>(k) / 2.f;
                band.push_back(s.prevPx + (px - s.prevPx) * f);
                band.push_back(s.prevPy + (py - s.prevPy) * f);
                band.push_back(hue);
            }
            s.prevPx = px;
            s.prevPy = py;
        }
        // Sizes deliberately fine: at low quality the internal res is 1/3 of
        // the display, so every point comes back ~3x fatter after the
        // bilinear upscale -- the old near-band multiplier (1.8x) read as
        // coarse blobs on a TV. Depth is conveyed mostly by brightness.
        pts.insert(pts.end(), farPts.begin(), farPts.end());
        endGroup(0.5f, std::max(1.f, basePointSize * 0.4f));
        pts.insert(pts.end(), midPts.begin(), midPts.end());
        endGroup(0.9f, std::max(1.f, basePointSize * 0.6f));
        pts.insert(pts.end(), nearPts.begin(), nearPts.end());
        endGroup(1.4f, basePointSize);
    }

    // Grid stamp: a dim lattice drawn for ONE frame every interval; from then
    // on it only lives in the feedback texture, where the warp's turbulence
    // pulls it apart like smoke -- the original Geiss's dissolving dot grids.
    if (params.gridEnabled && time - lastGridStamp_ >= std::max(1.f, params.gridIntervalS)) {
        lastGridStamp_ = time;
        int n = std::clamp(params.gridSize, 4, 36);
        float jx = (frand() - 0.5f) * 0.08f, jy = (frand() - 0.5f) * 0.08f;
        float hue = std::fmod(time * 0.03f, 1.f);
        for (int gy = 0; gy < n; ++gy) {
            for (int gx = 0; gx < n; ++gx) {
                pts.push_back(((gx + 0.5f) / n * 2.f - 1.f) * 0.94f + jx);
                pts.push_back(((gy + 0.5f) / n * 2.f - 1.f) * 0.94f + jy);
                pts.push_back(hue);
            }
        }
        endGroup(0.4f, std::max(2.f, basePointSize * 0.75f));
    }

    if (groupCount > 0) uploadWaveVerts(pts);
    for (size_t i = 0; i < groupCount; ++i) {
        glUniform1f(waveUniforms_.brightness, groups[i].brightness);
        glUniform1f(waveUniforms_.pointSize, groups[i].pointSize);
        glDrawArrays(GL_POINTS, groups[i].first, groups[i].count);
    }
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
