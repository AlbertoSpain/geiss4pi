#pragma once

// Cross-platform GLSL shader sources for the multi-effect engine
// (docs/architecture.md#gfx). Two dialects are maintained side by side:
//  - "Core"  -- GLSL 330 core, used on macOS (desktop GL 3.3 core context).
//  - "ES"    -- GLSL ES 100, used everywhere else (Linux desktop, and the
//              Raspberry Pi appliance via SDL's kmsdrm driver). The Pi 3B+'s
//              VideoCore IV / vc4 driver is GLES2-only (no GLES3), so this is
//              the real target dialect for the appliance.
// Palette uses the classic Inigo Quilez cosine palette formula:
// color(t) = a + b*cos(2*pi*(c*t + d)) -- a well-known, public technique,
// independent of any Geiss/MilkDrop source.
//
// All five effect types (docs/presets.md#effect) are fullscreen-fragment-shader
// techniques sharing one uniform interface, so the renderer's pipeline shape
// never changes -- only which fragment program runs for the "effect pass".
// A shared `foldUv()` applies the mirror/kaleidoscope post-transform before
// each effect samples/computes anything.

#include <cstdio>
#include <string>

namespace geiss4pi::shaders {

// ---------------------------------------------------------------------------
// Preambles
// ---------------------------------------------------------------------------
inline const char* kPreambleCore = "#version 330 core\n";
inline const char* kPreambleVertES = "#version 100\n";
// highp wherever the GPU has it: drivers that really run mediump at 16 bits
// break hash21 (its intermediates don't fit), which wipes out the particles and
// the turbulence. The Pi's vc4 computes in 32 bits either way.
inline const char* kPreambleFragES =
    "#version 100\n"
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n";

// ---------------------------------------------------------------------------
// Shared GLSL snippets (dialect-agnostic bodies)
// ---------------------------------------------------------------------------
inline const char* kPaletteFn = R"GLSL(
vec3 palette(float t, int idx, float phase) {
    vec3 a, b, c, d;
    if (idx == 0) { a = vec3(0.5,0.2,0.1); b = vec3(0.5,0.3,0.2); c = vec3(1.0,0.7,0.4); d = vec3(0.0,0.15,0.2); }
    else if (idx == 1) { a = vec3(0.2,0.4,0.5); b = vec3(0.2,0.3,0.4); c = vec3(1.0,1.0,1.0); d = vec3(0.3,0.5,0.7); }
    else if (idx == 2) { a = vec3(0.3,0.5,0.4); b = vec3(0.3,0.3,0.4); c = vec3(1.0,1.0,0.7); d = vec3(0.1,0.5,0.4); }
    else if (idx == 3) { a = vec3(0.6); b = vec3(0.4); c = vec3(1.0); d = vec3(0.0); }
    else { a = vec3(0.5); b = vec3(0.5); c = vec3(1.0); d = vec3(0.0,0.33,0.67); }
    return a + b * cos(6.28318 * (c * t + d + phase));
}
)GLSL";

inline const char* kMirrorFn = R"GLSL(
vec2 foldUv(vec2 uv, int mode) {
    vec2 c = uv - vec2(0.5);
    if (mode == 1) {
        c.x = abs(c.x);
        return c + vec2(0.5);
    } else if (mode == 2) {
        float r = length(c);
        float ang = atan(c.y, c.x);
        float wedge = 0.78539816; // pi/4 -> 8-fold symmetry
        ang = mod(ang, wedge * 2.0);
        if (ang > wedge) ang = wedge * 2.0 - ang;
        return vec2(cos(ang), sin(ang)) * r + vec2(0.5);
    }
    return uv;
}
)GLSL";

// Sine-free hash (Dave Hoskins' "hash without sine", public domain). The
// classic fract(sin(dot)*43758) hash costs a full sin() per call -- on the
// Pi's VideoCore IV sin() lowers to a multi-instruction polynomial, and the
// turbulence path calls this up to 16x per pixel, so the transcendental was
// a real per-pixel hotspot (and its precision degrades with large args).
inline const char* kHashFn = R"GLSL(
float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
)GLSL";

// Multiplicative feedback decay with a subtractive floor. Pure multiplication
// in an 8-bit target never reaches black (round(v*fb)==v for small v), which
// freezes trails into a permanent dim wash. Subtracting ~1 LSB per frame
// guarantees full decay to 0 within a few seconds.
//
// fbDitherLsb (0 = off): per-channel LSB of the feedback FBO's storage. The
// Pi renders into RGB565 FBOs (half the SDRAM traffic of RGBA8888, see
// Renderer.cpp), where a quantization step is 8x the subtractive floor, so
// decay alone can never cross one. Adding +-0.5 LSB of per-frame noise makes
// the hardware's round-to-nearest write go up/down stochastically: the
// expected value keeps decaying multiplicatively through the coarse grid,
// true black stays black (the noise alone never reaches the half-LSB
// rounding threshold), and the same noise breaks up banding on smooth glows
// -- the original Geiss ran 16-bit framebuffers with dither for the same
// reasons. fbQuantEmu additionally snaps the shader output to the 565 grid:
// dev-only (desktop), so macOS screenshots preview the Pi's real
// banding+noise on an RGBA8 FBO (GEISS4PI_DITHER565=1).
inline const char* kDecayFn = R"GLSL(
uniform vec3 fbDitherLsb;
uniform float fbQuantEmu;
vec3 decayColor(vec3 c, float fb) {
    // Space stays black. Bright areas burn off faster than dim ones, so nothing
    // can pile up into a white wash however long the trails are set, and the
    // subtraction clears the last grey haze. Trails end in the ambient glow
    // (kAmbientFn), which is black almost everywhere.
    float peak = max(c.r, max(c.g, c.b));
    float keep = min(fb, 0.985) - 0.11 * peak * peak;
    vec3 v = max(c * keep - vec3(2.5 / 255.0), vAmbient);
    if (fbDitherLsb.g > 0.0) {
        float n = hash21(gl_FragCoord.xy + fract(time * vec2(0.7131, 0.6491)) * 289.0) - 0.5;
        v = max(v + n * fbDitherLsb, vec3(0.0));
        if (fbQuantEmu > 0.5) {
            v = floor(v / fbDitherLsb + vec3(0.5)) * fbDitherLsb;
        }
    }
    return v;
}
)GLSL";

// Portable (GLSL ES 100 compatible, no derivatives) 2D value noise + a
// 2-octave turbulence helper. Used to give the warp effects genuine per-pixel
// organic variation -- the real Geiss plugin (github.com/geissomatik/geiss,
// BSD-3-Clause, see Proc_map.cpp) drives its warp from a precomputed
// per-pixel offset map that's regenerated in scrolling chunks over time, so
// neighbouring pixels don't all distort identically; a pure closed-form
// radial formula (rotate/swirl/wobble as a function of radius only, our
// original approach) is rotationally symmetric and reads as much "cleaner"/
// more mechanical than the original's chunky, boiling look. Live per-pixel
// noise is the natural modern-GPU equivalent of that idea without needing a
// separate chunk-scanning map texture/subsystem.
inline const char* kNoiseFn = R"GLSL(
float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(a, b, u.x) + (c - a) * u.y * (1.0 - u.x) + (d - b) * u.x * u.y;
}
vec2 turbulenceUv(vec2 p, float t) {
    float n1 = valueNoise(p * 3.0 + vec2(t * 0.31, -t * 0.19)) - 0.5;
    float n2 = valueNoise(p * 7.0 + vec2(-t * 0.47, t * 0.28)) - 0.5;
    return vec2(n1, n2);
}
)GLSL";

// Shared "journey" resample of the previous frame: a slowly wandering warp
// center (two-tone Lissajous, incommensurate frequencies -- like the original
// Geiss's drifting field centers), the preset's zoom/rotate as a gentle
// forward advance, and smoke turbulence so what's left behind boils apart
// instead of fading in place. EVERY effect samples its trails through this
// (the warp effect layers its richer swirl/wobble field on the same center,
// so switching effects never jumps). Requires kHashFn + kNoiseFn and the
// shared effect uniforms before it in the concatenation.
// journeyCenter depends only on `time` (constant per frame), so the two-tone
// Lissajous is evaluated once per frame on the CPU (Renderer::journeyCenter,
// which must stay formula-identical) and fed in as the journeyCtr uniform --
// it used to cost 4 transcendentals per pixel for a per-frame constant.
//
// rotateVec applies the polar warps' angular offset directly: identical to
// going through atan(c.y, c.x) and back, minus the per-pixel atan.
inline const char* kJourneyFn = R"GLSL(
vec2 rotateVec(vec2 v, float a) {
    float s = sin(a), c = cos(a);
    return vec2(v.x * c - v.y * s, v.x * s + v.y * c);
}
vec2 journeyCenter(float t) { return journeyCtr; }
vec2 journeyUv(vec2 uv, float t) {
    vec2 center = journeyCenter(t);
    vec2 warped = rotateVec(uv - center, rotate) * zoom + center;
    warped += turbulenceUv(uv * 4.0, t) * (0.008 + wobble * 0.025) * (0.5 + treble * 0.7);
    return warped;
}
)GLSL";

// ---------------------------------------------------------------------------
// Fullscreen quad vertex shader (used by every fragment shader below)
// ---------------------------------------------------------------------------
inline const std::string kQuadVertCore = std::string(kPreambleCore) + R"GLSL(
in vec2 aPos;
in vec2 aUv;
out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";

inline const std::string kQuadVertES = std::string(kPreambleVertES) + R"GLSL(
attribute vec2 aPos;
attribute vec2 aUv;
varying vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";

// A few faint nebula patches drifting behind every effect: enough for a sparse
// scene to read as deep space, never enough to stop the background being black. It is all low
// frequencies, so it's evaluated per vertex of the warp mesh (475 of them) and
// interpolated: practically free on the Pi, where a per-pixel version would not
// be. The uniforms have their own names because GLSL ES rejects one declared at
// different precisions in the two stages.
inline const char* kAmbientFn = R"GLSL(
uniform float ambTime;
uniform float ambLevel;
uniform int ambPalette;
uniform float ambPhase;
uniform int ambMirror;
vec3 ambientGlow(vec2 uv) {
    vec2 c = foldUv(uv, ambMirror) - vec2(0.5);
    c.x *= 1.7;
    float t = ambTime * 0.3;
    float a = sin(c.x * 3.3 + t + 1.7 * sin(c.y * 2.9 - t * 0.8));
    float b = sin(c.y * 4.1 - t * 0.7 + 1.9 * sin(c.x * 2.3 + t * 0.6) + 2.0);
    float clouds = smoothstep(0.1, 2.0, a + b); // patches with black between them
    float hue = 0.22 * (a - b) + 0.45 * length(c) + ambPhase;
    return palette(hue, ambPalette, 0.0) * clouds * ambLevel;
}
)GLSL";

// ---------------------------------------------------------------------------
// Effect pass vertex shader: a coarse grid instead of a fullscreen quad
// (docs/workplan.md#A7.3), carrying the ambient glow and, for warp_feedback, a
// per-vertex UV displacement (aDisp) computed on the CPU from preset equations;
// the GPU interpolates both across each cell -- MilkDrop's warp-mesh idea,
// GLES2-safe.
// ---------------------------------------------------------------------------
inline const std::string kMeshVertCore = std::string(kPreambleCore) + kPaletteFn + kMirrorFn + kAmbientFn + R"GLSL(
in vec2 aPos;
in vec2 aDisp;
out vec2 vUv;
out vec2 vDisp;
out vec3 vAmbient;
void main() {
    vUv = aPos * 0.5 + 0.5;
    vAmbient = ambientGlow(vUv);
    vDisp = aDisp;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";

inline const std::string kMeshVertES = std::string(kPreambleVertES) + kPaletteFn + kMirrorFn + kAmbientFn + R"GLSL(
attribute vec2 aPos;
attribute vec2 aDisp;
varying vec2 vUv;
varying vec2 vDisp;
varying vec3 vAmbient;
void main() {
    vUv = aPos * 0.5 + 0.5;
    vAmbient = ambientGlow(vUv);
    vDisp = aDisp;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";

// Derive the warp-mesh variant of a warp fragment shader: declare the vDisp
// varying and add the mesh-interpolated displacement to the sample position
// right before the feedback texture read. String surgery instead of a second
// hand-maintained copy of the shader; both anchors are load-bearing -- if a
// future edit renames them, the fprintf below fires on the first frame.
inline std::string withMeshDisplacement(std::string src, bool es) {
    const std::string decl = es ? "varying vec2 vUv;" : "in vec2 vUv;";
    const std::string hook = "vec3 col = texture";
    size_t declPos = src.find(decl);
    size_t hookPos = src.find(hook);
    if (declPos == std::string::npos || hookPos == std::string::npos) {
        std::fprintf(stderr, "withMeshDisplacement: anchor not found, mesh warp disabled\n");
        return src;
    }
    src.insert(hookPos, "warped += vDisp;\n    ");
    src.insert(declPos + decl.size(), es ? "\nvarying vec2 vDisp;" : "\nin vec2 vDisp;");
    return src;
}

// ---------------------------------------------------------------------------
// Present pass: blit the effect FBO to the screen, plus the beat flash (added
// here rather than as a second fullscreen blended quad at display resolution).
// `punch` zooms the whole picture in for an instant on beats; living outside
// the feedback loop it hits crisply and leaves no trace in the trails.
// ---------------------------------------------------------------------------
inline const std::string kPresentVertCore = std::string(kPreambleCore) + R"GLSL(
in vec2 aPos;
in vec2 aUv;
uniform float punch;
out vec2 vUv;
void main() {
    vUv = (aUv - 0.5) * (1.0 - punch) + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";

inline const std::string kPresentVertES = std::string(kPreambleVertES) + R"GLSL(
attribute vec2 aPos;
attribute vec2 aUv;
uniform float punch;
varying vec2 vUv;
void main() {
    vUv = (aUv - 0.5) * (1.0 - punch) + 0.5;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)GLSL";

inline const std::string kPresentFragCore = std::string(kPreambleCore) + R"GLSL(
uniform sampler2D tex;
uniform float flash;
uniform float gain;
in vec2 vUv;
out vec4 fragColor;
void main() { fragColor = vec4((texture(tex, vUv).rgb + vec3(flash)) * gain, 1.0); }
)GLSL";

inline const std::string kPresentFragES = std::string(kPreambleFragES) + R"GLSL(
uniform sampler2D tex;
uniform float flash;
uniform float gain;
varying vec2 vUv;
void main() { gl_FragColor = vec4((texture2D(tex, vUv).rgb + vec3(flash)) * gain, 1.0); }
)GLSL";

// ---------------------------------------------------------------------------
// Waveform seed pass: each vertex is (clipX, clipY, t); color from the palette.
// Some palettes pass through black, which cut a hole in the wave: waveColor
// lifts those stretches to a dim warm white (`waveLift`, lower where trails
// pile up on themselves and would wash out).
// ---------------------------------------------------------------------------
inline const char* kWaveColorFn = R"GLSL(
uniform float waveLift;
vec3 waveColor(vec3 c) {
    c = max(c, vec3(0.0));
    float missing = max(0.0, waveLift - max(c.r, max(c.g, c.b)));
    return c + missing * vec3(1.0, 0.85, 0.75);
}
)GLSL";

inline const std::string kWaveformVertCore = std::string(kPreambleCore) + R"GLSL(
in vec3 aPosT;
uniform int paletteIndex;
uniform float paletteCyclePhase;
uniform float brightness;
uniform float pointSize;
out vec3 vColor;

)GLSL" + kPaletteFn + kWaveColorFn + R"GLSL(
void main() {
    gl_Position = vec4(aPosT.xy, 0.0, 1.0);
    gl_PointSize = pointSize;
    vColor = waveColor(palette(aPosT.z, paletteIndex, paletteCyclePhase)) * brightness;
}
)GLSL";

inline const std::string kWaveformFragCore = std::string(kPreambleCore) + R"GLSL(
in vec3 vColor;
out vec4 fragColor;
void main() { fragColor = vec4(vColor, 1.0); }
)GLSL";

inline const std::string kWaveformVertES = std::string(kPreambleVertES) + R"GLSL(
attribute vec3 aPosT;
uniform int paletteIndex;
uniform float paletteCyclePhase;
uniform float brightness;
uniform float pointSize;
varying vec3 vColor;

)GLSL" + kPaletteFn + kWaveColorFn + R"GLSL(
void main() {
    gl_Position = vec4(aPosT.xy, 0.0, 1.0);
    gl_PointSize = pointSize;
    vColor = waveColor(palette(aPosT.z, paletteIndex, paletteCyclePhase)) * brightness;
}
)GLSL";

inline const std::string kWaveformFragES = std::string(kPreambleFragES) + R"GLSL(
varying vec3 vColor;
void main() { gl_FragColor = vec4(vColor, 1.0); }
)GLSL";

// ---------------------------------------------------------------------------
// Common uniform block shared by every effect fragment shader.
// ---------------------------------------------------------------------------
inline const char* kEffectUniformsCore = R"GLSL(
uniform sampler2D prevTex;
uniform sampler2D spectrumTex;
uniform float time;
uniform float zoom;
uniform float rotate;
uniform float swirl;
uniform float wobble;
uniform float wobbleSpeed;
uniform float feedback;
uniform float density;
uniform int mirrorMode;
uniform int paletteIndex;
uniform float paletteCyclePhase;
uniform float bass;
uniform float mid;
uniform float treble;
uniform float energy;
uniform float beatImpulse;
uniform vec2 journeyCtr;
in vec2 vUv;
in vec3 vAmbient;
out vec4 fragColor;
)GLSL";

inline const char* kEffectUniformsES = R"GLSL(
uniform sampler2D prevTex;
uniform sampler2D spectrumTex;
uniform float time;
uniform float zoom;
uniform float rotate;
uniform float swirl;
uniform float wobble;
uniform float wobbleSpeed;
uniform float feedback;
uniform float density;
uniform int mirrorMode;
uniform int paletteIndex;
uniform float paletteCyclePhase;
uniform float bass;
uniform float mid;
uniform float treble;
uniform float energy;
uniform float beatImpulse;
uniform vec2 journeyCtr;
varying vec2 vUv;
varying vec3 vAmbient;
)GLSL";

// ---------------------------------------------------------------------------
// Effect 0: warp_feedback -- Geiss-style polar warp + feedback trails.
// ---------------------------------------------------------------------------
inline const std::string kWarpFeedbackFragCore = std::string(kPreambleCore) + kEffectUniformsCore + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    // Wandering warp center (see kJourneyFn): with no stationary fixed
    // point, trails can't accumulate into a knot.
    vec2 center = journeyCenter(time);
    vec2 c = uv - center;
    float r = length(c);
    // Damp all angular motion near the center: an exact per-pixel polar warp
    // otherwise winds content infinitely around its fixed point (the "black
    // hole" artifact -- Geiss's coarse interpolated warp grid had no such
    // singularity). Outer spirals are unaffected.
    float spin = smoothstep(0.0, 0.15, r);
    float ang = (rotate + swirl * r) * spin;
    ang += wobble * 0.1 * sin(time * wobbleSpeed + r * 10.0) * spin;
    ang += density * 0.05 * sin(time * wobbleSpeed * 2.3 + r * 17.0) * spin;
    vec2 warped = rotateVec(c, ang) * zoom + center;
    // Enhanced multi-layer turbulence for richer organic motion
    vec2 turb1 = turbulenceUv(uv * 4.0, time) * (0.01 + wobble * 0.03) * (0.4 + treble * 0.8);
    vec2 turb2 = turbulenceUv(uv * 8.5, time * 0.7) * (0.005 + wobble * 0.015) * (0.3 + treble * 0.5);
    warped += turb1 + turb2;
    vec3 col = texture(prevTex, warped).rgb;
    // Slightly increased feedback (0.95-0.99) for richer trails, with bass boost
    float enhancedFeedback = mix(feedback, 1.0, bass * 0.04);
    fragColor = vec4(decayColor(col, enhancedFeedback), 1.0);
}
)GLSL";

inline const std::string kWarpFeedbackFragES = std::string(kPreambleFragES) + kEffectUniformsES + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    // Wandering warp center (see kJourneyFn): with no stationary fixed
    // point, trails can't accumulate into a knot.
    vec2 center = journeyCenter(time);
    vec2 c = uv - center;
    float r = length(c);
    // Damp all angular motion near the center: an exact per-pixel polar warp
    // otherwise winds content infinitely around its fixed point (the "black
    // hole" artifact -- Geiss's coarse interpolated warp grid had no such
    // singularity). Outer spirals are unaffected.
    float spin = smoothstep(0.0, 0.15, r);
    float ang = (rotate + swirl * r) * spin;
    ang += wobble * 0.1 * sin(time * wobbleSpeed + r * 10.0) * spin;
    ang += density * 0.05 * sin(time * wobbleSpeed * 2.3 + r * 17.0) * spin;
    vec2 warped = rotateVec(c, ang) * zoom + center;
    // Single-octave turbulence on the ES/Pi path: the second fine-detail
    // octave (uv * 8.5) is not resolvable at the appliance's reduced internal
    // resolutions and costs another 8 hashes per pixel (the Core/desktop
    // shader keeps both octaves).
    vec2 turb1 = turbulenceUv(uv * 4.0, time) * (0.01 + wobble * 0.03) * (0.4 + treble * 0.8);
    warped += turb1;
    vec3 col = texture2D(prevTex, warped).rgb;
    // Slightly increased feedback (0.95-0.99) for richer trails, with bass boost
    float enhancedFeedback = mix(feedback, 1.0, bass * 0.04);
    gl_FragColor = vec4(decayColor(col, enhancedFeedback), 1.0);
}
)GLSL";

// ---------------------------------------------------------------------------
// Effect 1: particles -- procedural audio-reactive particle field (3 fixed
// layers; `density` scales the particle count, not the loop trip count, so the
// loop bound stays a compile-time constant everywhere, incl. old GLES2).
// ---------------------------------------------------------------------------
inline const std::string kParticlesFragCore = std::string(kPreambleCore) + kEffectUniformsCore + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + kPaletteFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    vec3 prevCol = decayColor(texture(prevTex, journeyUv(uv, time)).rgb, feedback);
    vec3 glowSum = vec3(0.0);
    vec2 p = (uv - vec2(0.5)) * vec2(1.7, 1.0);
    float cellBase = mix(3.0, 8.0, density);
    // Three depths, nearer ones bigger and drifting faster. Each particle stays
    // inside its own cell, or its neighbor's edge would cut it in half.
    for (int i = 0; i < 3; i++) {
        float fi = float(i);
        float scale = cellBase * (1.0 + fi * 0.8);
        vec2 g = p * scale + vec2(time * (0.25 - fi * 0.06), time * 0.09 * (fi - 1.0)) + fi * 7.3;
        vec2 cell = floor(g);
        vec2 f = fract(g);
        vec2 rnd = vec2(hash21(cell + fi * 13.0), hash21(cell + fi * 13.0 + vec2(37.0, 17.0)));
        vec2 center = vec2(0.5) + 0.22 * vec2(sin(time * 0.6 + rnd.x * 6.2831), cos(time * 0.8 + rnd.y * 6.2831));
        float size = (0.1 + 0.16 * rnd.y) * (0.7 + 0.5 * bass + 0.4 * beatImpulse);
        float glow = 1.0 - smoothstep(0.0, size, length(f - center));
        float on = step(0.3, rnd.x); // some cells stay empty, so no grid shows
        glowSum += palette(rnd.x * 1.4 + paletteCyclePhase, paletteIndex, 0.0) * (glow * glow * on * (1.0 - fi * 0.22));
    }
    vec3 col = max(prevCol, glowSum * (0.55 + 0.45 * beatImpulse + 0.2 * treble));
    fragColor = vec4(col, 1.0);
}
)GLSL";

inline const std::string kParticlesFragES = std::string(kPreambleFragES) + kEffectUniformsES + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + kPaletteFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    vec3 prevCol = decayColor(texture2D(prevTex, journeyUv(uv, time)).rgb, feedback);
    vec3 glowSum = vec3(0.0);
    vec2 p = (uv - vec2(0.5)) * vec2(1.7, 1.0);
    float cellBase = mix(3.0, 8.0, density);
    // Three depths, nearer ones bigger and drifting faster. Each particle stays
    // inside its own cell, or its neighbor's edge would cut it in half.
    for (int i = 0; i < 3; i++) {
        float fi = float(i);
        float scale = cellBase * (1.0 + fi * 0.8);
        vec2 g = p * scale + vec2(time * (0.25 - fi * 0.06), time * 0.09 * (fi - 1.0)) + fi * 7.3;
        vec2 cell = floor(g);
        vec2 f = fract(g);
        vec2 rnd = vec2(hash21(cell + fi * 13.0), hash21(cell + fi * 13.0 + vec2(37.0, 17.0)));
        vec2 center = vec2(0.5) + 0.22 * vec2(sin(time * 0.6 + rnd.x * 6.2831), cos(time * 0.8 + rnd.y * 6.2831));
        float size = (0.1 + 0.16 * rnd.y) * (0.7 + 0.5 * bass + 0.4 * beatImpulse);
        float glow = 1.0 - smoothstep(0.0, size, length(f - center));
        float on = step(0.3, rnd.x); // some cells stay empty, so no grid shows
        glowSum += palette(rnd.x * 1.4 + paletteCyclePhase, paletteIndex, 0.0) * (glow * glow * on * (1.0 - fi * 0.22));
    }
    vec3 col = max(prevCol, glowSum * (0.55 + 0.45 * beatImpulse + 0.2 * treble));
    gl_FragColor = vec4(col, 1.0);
}
)GLSL";

// ---------------------------------------------------------------------------
// Effect 2: plasma -- layered procedural noise fields modulated by audio bands.
// plasmaShade keeps only its crests, as filaments of light on black: at full
// brightness everywhere it was a flat wall of color that swallowed the waveform.
// ---------------------------------------------------------------------------
inline const char* kPlasmaShadeFn = R"GLSL(
float plasmaShade(float v) {
    float ridge = 0.5 + 0.5 * sin(v * 2.6);
    ridge *= ridge;
    return 0.6 * ridge * ridge * (0.45 + 0.25 * energy + 0.4 * beatImpulse);
}
)GLSL";

inline const std::string kPlasmaFragCore = std::string(kPreambleCore) + kEffectUniformsCore + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + kPaletteFn + kPlasmaShadeFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    float freqScale = mix(2.0, 10.0, density);
    float v = 0.0;
    v += sin((uv.x * freqScale + time * 0.6) + bass * 5.0);
    v += sin((uv.y * freqScale - time * 0.5) + mid * 4.0);
    v += sin((uv.x + uv.y) * freqScale + time * 0.3);
    v += sin(length(uv - vec2(0.5)) * freqScale * 1.6 - time * 0.8 + treble * 3.5);
    // Additional high-frequency ripple layer
    v += 0.4 * sin((uv.x * freqScale * 2.5 + uv.y * freqScale * 1.7) + time * 1.1 + energy * 2.0);
    float t = v * 0.12 + 0.5;
    vec3 col = palette(t, paletteIndex, paletteCyclePhase);
    vec3 prevCol = decayColor(texture(prevTex, journeyUv(uv, time)).rgb, feedback * 0.9);
    fragColor = vec4(max(col * plasmaShade(v), prevCol), 1.0);
}
)GLSL";

inline const std::string kPlasmaFragES = std::string(kPreambleFragES) + kEffectUniformsES + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + kPaletteFn + kPlasmaShadeFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    float freqScale = mix(2.0, 10.0, density);
    float v = 0.0;
    v += sin((uv.x * freqScale + time * 0.6) + bass * 5.0);
    v += sin((uv.y * freqScale - time * 0.5) + mid * 4.0);
    v += sin((uv.x + uv.y) * freqScale + time * 0.3);
    v += sin(length(uv - vec2(0.5)) * freqScale * 1.6 - time * 0.8 + treble * 3.5);
    // Additional high-frequency ripple layer
    v += 0.4 * sin((uv.x * freqScale * 2.5 + uv.y * freqScale * 1.7) + time * 1.1 + energy * 2.0);
    float t = v * 0.12 + 0.5;
    vec3 col = palette(t, paletteIndex, paletteCyclePhase);
    vec3 prevCol = decayColor(texture2D(prevTex, journeyUv(uv, time)).rgb, feedback * 0.9);
    gl_FragColor = vec4(max(col * plasmaShade(v), prevCol), 1.0);
}
)GLSL";

// ---------------------------------------------------------------------------
// Effect 3: tunnel -- log-polar "infinite tunnel" with scrolling depth bands.
// ---------------------------------------------------------------------------
inline const std::string kTunnelFragCore = std::string(kPreambleCore) + kEffectUniformsCore + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + kPaletteFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    vec2 c = uv - vec2(0.5);
    float r = max(length(c), 0.0001);
    float ang = atan(c.y, c.x);
    float depth = log(r);
    float freq = mix(2.0, 10.0, density);
    float bands = fract(depth * freq - time * 0.6);
    vec3 bandColor = palette(bands, paletteIndex, paletteCyclePhase);
    float ring = 1.0 - smoothstep(0.0, 0.22, abs(bands - 0.5)); // lines of light, black between
    vec3 prevCol = decayColor(texture(prevTex, journeyUv(uv, time)).rgb, feedback);
    vec3 col = max(prevCol, bandColor * (bass * 0.3 + 0.2 + 0.3 * beatImpulse) * ring * smoothstep(0.02, 0.3, r));
    fragColor = vec4(col, 1.0);
}
)GLSL";

inline const std::string kTunnelFragES = std::string(kPreambleFragES) + kEffectUniformsES + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + kPaletteFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    vec2 c = uv - vec2(0.5);
    float r = max(length(c), 0.0001);
    float ang = atan(c.y, c.x);
    float depth = log(r);
    float freq = mix(2.0, 10.0, density);
    float bands = fract(depth * freq - time * 0.6);
    vec3 bandColor = palette(bands, paletteIndex, paletteCyclePhase);
    float ring = 1.0 - smoothstep(0.0, 0.22, abs(bands - 0.5)); // lines of light, black between
    vec3 prevCol = decayColor(texture2D(prevTex, journeyUv(uv, time)).rgb, feedback);
    vec3 col = max(prevCol, bandColor * (bass * 0.3 + 0.2 + 0.3 * beatImpulse) * ring * smoothstep(0.02, 0.3, r));
    gl_FragColor = vec4(col, 1.0);
}
)GLSL";

// ---------------------------------------------------------------------------
// Effect 4: spectrum -- FFT bins drawn directly as a radial spectrum, sampled
// from a small 1D-ish texture (dynamic-index-safe on every GLES2 driver,
// unlike indexing a uniform float array with a non-constant expression).
// ---------------------------------------------------------------------------
inline const std::string kSpectrumFragCore = std::string(kPreambleCore) + kEffectUniformsCore + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + kPaletteFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    vec2 c = (uv - vec2(0.5)) * vec2(1.7, 1.0);
    float r = length(c);
    // Bass at the bottom, treble at the top, same on both sides: no seam, and
    // the busy half of the spectrum isn't squeezed into one corner. The tilt
    // makes up for music having far less energy up there.
    float a01 = abs(atan(c.x, -c.y)) / 3.14159265;
    float mag = sqrt(min(texture(spectrumTex, vec2(0.02 + a01 * 0.8, 0.5)).r * (1.0 + 7.0 * a01), 1.0));
    float inner = 0.13 + 0.03 * beatImpulse;
    float len = mix(0.25, 0.75, density) * mag;
    float d = (r - inner) / max(len, 0.01);
    float spokes = smoothstep(0.15, 0.45, abs(fract(a01 * 24.0) - 0.5));
    float bar = step(inner, r) * (1.0 - smoothstep(0.7, 1.0, d)) * (0.35 + 0.65 * spokes);
    float ring = 1.0 - smoothstep(0.0, 0.012, abs(r - inner));
    vec3 col = palette(a01 * 0.8 + 0.3 * d, paletteIndex, paletteCyclePhase) * (bar * (0.4 + 0.4 * mag) + ring * 0.7);
    vec3 prevCol = decayColor(texture(prevTex, journeyUv(uv, time)).rgb, feedback);
    fragColor = vec4(max(col, prevCol), 1.0);
}
)GLSL";

inline const std::string kSpectrumFragES = std::string(kPreambleFragES) + kEffectUniformsES + kMirrorFn + kHashFn + kDecayFn + kNoiseFn + kJourneyFn + kPaletteFn + R"GLSL(
void main() {
    vec2 uv = foldUv(vUv, mirrorMode);
    vec2 c = (uv - vec2(0.5)) * vec2(1.7, 1.0);
    float r = length(c);
    // Bass at the bottom, treble at the top, same on both sides: no seam, and
    // the busy half of the spectrum isn't squeezed into one corner. The tilt
    // makes up for music having far less energy up there.
    float a01 = abs(atan(c.x, -c.y)) / 3.14159265;
    float mag = sqrt(min(texture2D(spectrumTex, vec2(0.02 + a01 * 0.8, 0.5)).r * (1.0 + 7.0 * a01), 1.0));
    float inner = 0.13 + 0.03 * beatImpulse;
    float len = mix(0.25, 0.75, density) * mag;
    float d = (r - inner) / max(len, 0.01);
    float spokes = smoothstep(0.15, 0.45, abs(fract(a01 * 24.0) - 0.5));
    float bar = step(inner, r) * (1.0 - smoothstep(0.7, 1.0, d)) * (0.35 + 0.65 * spokes);
    float ring = 1.0 - smoothstep(0.0, 0.012, abs(r - inner));
    vec3 col = palette(a01 * 0.8 + 0.3 * d, paletteIndex, paletteCyclePhase) * (bar * (0.4 + 0.4 * mag) + ring * 0.7);
    vec3 prevCol = decayColor(texture2D(prevTex, journeyUv(uv, time)).rgb, feedback);
    gl_FragColor = vec4(max(col, prevCol), 1.0);
}
)GLSL";

// ---------------------------------------------------------------------------
// Text overlay: textured quad (RGBA glyph atlas from SDL_ttf), alpha-blended,
// reuses the fullscreen-quad vertex shader's (aPos, aUv) layout.
// ---------------------------------------------------------------------------
inline const std::string kTextFragCore = std::string(kPreambleCore) + R"GLSL(
uniform sampler2D tex;
uniform vec3 tint;
in vec2 vUv;
out vec4 fragColor;
void main() {
    vec4 s = texture(tex, vUv);
    fragColor = vec4(tint * s.r, s.a);
}
)GLSL";

inline const std::string kTextFragES = std::string(kPreambleFragES) + R"GLSL(
uniform sampler2D tex;
uniform vec3 tint;
varying vec2 vUv;
void main() {
    vec4 s = texture2D(tex, vUv);
    gl_FragColor = vec4(tint * s.r, s.a);
}
)GLSL";

// ---------------------------------------------------------------------------
// Flat color rect with alpha (dim backdrops, panels, accent bars, progress
// dots for the setup-wizard UI -- docs/architecture.md#ui). Reuses the
// fullscreen-quad vertex shader's (aPos, aUv) layout (uv unused here).
// ---------------------------------------------------------------------------
inline const std::string kColorFragCore = std::string(kPreambleCore) + R"GLSL(
uniform vec4 color;
out vec4 fragColor;
void main() {
    fragColor = color;
}
)GLSL";

inline const std::string kColorFragES = std::string(kPreambleFragES) + R"GLSL(
uniform vec4 color;
void main() {
    gl_FragColor = color;
}
)GLSL";

// ---------------------------------------------------------------------------
// Rounded rect via a signed-distance function, drawn on the shared quad
// layout (uv 0..1 across the rect). `soft` is the edge falloff in pixels:
// ~1.5 gives an antialiased panel edge, large values (20-30) turn the same
// shape into a soft drop shadow. radius = h/2 with w == h yields a circle;
// with w > h, a pill. One shader covers every card/pill/dot/shadow the
// overlay UI needs (docs/architecture.md#ui). GLES2 note: `half` is a
// reserved word in GLSL ES 100, hence `inner`.
// ---------------------------------------------------------------------------
inline const char* kRoundedRectBody = R"GLSL(
void main() {
    vec2 p = (vUv - vec2(0.5)) * rectSize;
    vec2 inner = max(rectSize * 0.5 - vec2(radius + soft), vec2(0.0));
    vec2 d2 = abs(p) - inner;
    float d = length(max(d2, vec2(0.0))) + min(max(d2.x, d2.y), 0.0) - radius;
    float alpha = 1.0 - smoothstep(0.0, max(soft, 1.0), d);
    OUT_COLOR = vec4(color.rgb, color.a * alpha);
}
)GLSL";

inline const std::string kRoundedRectFragCore = std::string(kPreambleCore) + R"GLSL(
uniform vec4 color;
uniform vec2 rectSize;
uniform float radius;
uniform float soft;
in vec2 vUv;
out vec4 fragColor;
#define OUT_COLOR fragColor
)GLSL" + kRoundedRectBody;

inline const std::string kRoundedRectFragES = std::string(kPreambleFragES) + R"GLSL(
uniform vec4 color;
uniform vec2 rectSize;
uniform float radius;
uniform float soft;
varying vec2 vUv;
#define OUT_COLOR gl_FragColor
)GLSL" + kRoundedRectBody;

// ---------------------------------------------------------------------------
// Vertical two-stop gradient (uv.y = 0 at the top of the rect, matching the
// quad layout used by TextRenderer). Backdrop for the setup wizard.
// ---------------------------------------------------------------------------
inline const std::string kVGradientFragCore = std::string(kPreambleCore) + R"GLSL(
uniform vec4 topColor;
uniform vec4 bottomColor;
in vec2 vUv;
out vec4 fragColor;
void main() { fragColor = mix(topColor, bottomColor, vUv.y); }
)GLSL";

inline const std::string kVGradientFragES = std::string(kPreambleFragES) + R"GLSL(
uniform vec4 topColor;
uniform vec4 bottomColor;
varying vec2 vUv;
void main() { gl_FragColor = mix(topColor, bottomColor, vUv.y); }
)GLSL";

} // namespace geiss4pi::shaders
