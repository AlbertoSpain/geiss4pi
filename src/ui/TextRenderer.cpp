#include "ui/TextRenderer.h"
#include "gfx/GlHeaders.h"
#include "gfx/Shaders.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <algorithm>
#include <cstdio>

namespace geiss4pi {

namespace {

// Static UI strings (menu, wizard) are a few dozen; the HUD churns new
// strings a few times a second. The cap bounds GPU memory; on overflow the
// whole cache is dropped (simpler than LRU, and hit rarely enough --
// roughly once a minute of HUD-on -- that the one-frame re-rasterization
// spike doesn't matter).
constexpr size_t kMaxCacheEntries = 96;

unsigned compileShader(unsigned type, const char* src) {
    unsigned shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    int ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::fprintf(stderr, "TextRenderer shader compile error: %s\n", log);
    }
    return shader;
}

unsigned linkProgram(const char* vertSrc, const char* fragSrc) {
    unsigned vs = compileShader(GL_VERTEX_SHADER, vertSrc);
    unsigned fs = compileShader(GL_FRAGMENT_SHADER, fragSrc);
    unsigned prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aUv");
    glLinkProgram(prog);
    int ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        std::fprintf(stderr, "TextRenderer program link error: %s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

} // namespace

TextRenderer::~TextRenderer() {
    for (TTF_Font*& font : fonts_) {
        if (font) TTF_CloseFont(font);
        font = nullptr;
    }
    // GL objects (cache textures, programs, buffers) are reclaimed at process
    // exit, consistent with Renderer::shutdown().
}

bool TextRenderer::init(int pointSize) {
    if (TTF_Init() != 0) {
        std::fprintf(stderr, "TextRenderer: TTF_Init failed: %s (on-screen text disabled)\n", TTF_GetError());
        return true;
    }

    // Common monospace font locations across our target platforms. Sizing/
    // fallback is best-effort: if none are found, on-screen text is simply
    // skipped (never a hard failure -- see class comment).
    const char* candidates[] = {
        "/System/Library/Fonts/Menlo.ttc",                     // macOS (has U+2713 etc.; Andale Mono doesn't)
        "/System/Library/Fonts/Supplemental/Andale Mono.ttf",  // macOS fallback
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", // Debian / Raspberry Pi OS
        "/usr/share/fonts/truetype/freefont/FreeMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
    };
    const int sizes[3] = {
        std::max(11, (pointSize * 4) / 5), // Small
        pointSize,                          // Body
        (pointSize * 19) / 10,              // Title
    };
    for (const char* path : candidates) {
        fonts_[0] = TTF_OpenFont(path, sizes[0]);
        if (!fonts_[0]) continue;
        fonts_[1] = TTF_OpenFont(path, sizes[1]);
        fonts_[2] = TTF_OpenFont(path, sizes[2]);
        break;
    }
    if (!fonts_[1]) {
        std::fprintf(stderr, "TextRenderer: no system font found; on-screen text disabled\n");
        return true;
    }

    float quad[] = {
        0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 1.f, 1.f, 1.f, 1.f,
        0.f, 0.f, 0.f, 0.f, 1.f, 1.f, 1.f, 1.f, 0.f, 1.f, 0.f, 1.f,
    };
#if GEISS4PI_GL_CORE
    glGenVertexArrays(1, &quadVao_);
    glBindVertexArray(quadVao_);
#endif
    glGenBuffers(1, &quadVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_DYNAMIC_DRAW);
#if GEISS4PI_GL_CORE
    glBindVertexArray(0);
#endif

#if GEISS4PI_GL_CORE
    program_ = linkProgram(shaders::kQuadVertCore.c_str(), shaders::kTextFragCore.c_str());
    rectProgram_ = linkProgram(shaders::kQuadVertCore.c_str(), shaders::kColorFragCore.c_str());
    roundedProgram_ = linkProgram(shaders::kQuadVertCore.c_str(), shaders::kRoundedRectFragCore.c_str());
    gradientProgram_ = linkProgram(shaders::kQuadVertCore.c_str(), shaders::kVGradientFragCore.c_str());
#else
    program_ = linkProgram(shaders::kQuadVertES.c_str(), shaders::kTextFragES.c_str());
    rectProgram_ = linkProgram(shaders::kQuadVertES.c_str(), shaders::kColorFragES.c_str());
    roundedProgram_ = linkProgram(shaders::kQuadVertES.c_str(), shaders::kRoundedRectFragES.c_str());
    gradientProgram_ = linkProgram(shaders::kQuadVertES.c_str(), shaders::kVGradientFragES.c_str());
#endif
    return true;
}

const TextRenderer::CachedText* TextRenderer::textureFor(const std::string& text, FontSize size) {
    int idx = static_cast<int>(size);
    if (!fonts_[idx]) return nullptr;

    std::string key;
    key.reserve(text.size() + 2);
    key.push_back(static_cast<char>('0' + idx));
    key.push_back('\x1F');
    key += text.empty() ? " " : text;

    auto it = cache_.find(key);
    if (it != cache_.end()) return &it->second;

    if (cache_.size() >= kMaxCacheEntries) {
        for (auto& kv : cache_) glDeleteTextures(1, &kv.second.tex);
        cache_.clear();
    }

    SDL_Color white{255, 255, 255, 255};
    SDL_Surface* surf = TTF_RenderUTF8_Blended(fonts_[idx], text.empty() ? " " : text.c_str(), white);
    if (!surf) return nullptr;
    SDL_Surface* rgba = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(surf);
    if (!rgba) return nullptr;

    CachedText entry;
    entry.w = rgba->w;
    entry.h = rgba->h;
    glGenTextures(1, &entry.tex);
    glBindTexture(GL_TEXTURE_2D, entry.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, entry.w, entry.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba->pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    SDL_FreeSurface(rgba);

    return &cache_.emplace(std::move(key), entry).first->second;
}

void TextRenderer::submitQuad(float x, float y, float w, float h, int screenW, int screenH) {
    // Pixel rect -> NDC quad (top-left origin, y grows down like screen
    // coords). uv.y=0 must land on the TOP edge (row 0 of rasterized text /
    // top gradient stop) -- getting this backwards renders text upside down.
    float x0 = (x / screenW) * 2.f - 1.f;
    float y0 = 1.f - (y / screenH) * 2.f;
    float x1 = ((x + w) / screenW) * 2.f - 1.f;
    float y1 = 1.f - ((y + h) / screenH) * 2.f;

    float quad[] = {
        x0, y0, 0.f, 0.f, x1, y0, 1.f, 0.f, x1, y1, 1.f, 1.f,
        x0, y0, 0.f, 0.f, x1, y1, 1.f, 1.f, x0, y1, 0.f, 1.f,
    };

#if GEISS4PI_GL_CORE
    glBindVertexArray(quadVao_);
#endif
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(quad), quad);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glDrawArrays(GL_TRIANGLES, 0, 6);
#if GEISS4PI_GL_CORE
    glBindVertexArray(0);
#endif
}

void TextRenderer::draw(const std::string& text, float x, float y, float r, float g, float b, int screenW,
                         int screenH, FontSize size) {
    if (screenW <= 0 || screenH <= 0) return;
    const CachedText* entry = textureFor(text, size);
    if (!entry || entry->w == 0 || entry->h == 0) return;

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(program_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, entry->tex);
    glUniform1i(glGetUniformLocation(program_, "tex"), 0);
    glUniform3f(glGetUniformLocation(program_, "tint"), r, g, b);
    submitQuad(x, y, static_cast<float>(entry->w), static_cast<float>(entry->h), screenW, screenH);
    glDisable(GL_BLEND);
}

void TextRenderer::drawCentered(const std::string& text, float centerX, float y, float r, float g, float b,
                                 int screenW, int screenH, FontSize size) {
    int w = 0, h = 0;
    measure(text, w, h, size);
    draw(text, centerX - static_cast<float>(w) / 2.f, y, r, g, b, screenW, screenH, size);
}

void TextRenderer::measure(const std::string& text, int& outW, int& outH, FontSize size) const {
    outW = 0;
    outH = 0;
    TTF_Font* font = fonts_[static_cast<int>(size)];
    if (!font) return;
    TTF_SizeUTF8(font, text.empty() ? " " : text.c_str(), &outW, &outH);
}

int TextRenderer::lineHeight(FontSize size) const {
    TTF_Font* font = fonts_[static_cast<int>(size)];
    return font ? TTF_FontHeight(font) : 0;
}

void TextRenderer::drawRect(float x, float y, float w, float h, float r, float g, float b, float a,
                            int screenW, int screenH) {
    if (screenW <= 0 || screenH <= 0) return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(rectProgram_);
    glUniform4f(glGetUniformLocation(rectProgram_, "color"), r, g, b, a);
    submitQuad(x, y, w, h, screenW, screenH);
    glDisable(GL_BLEND);
}

void TextRenderer::drawRoundedRect(float x, float y, float w, float h, float radius, float soft, float r,
                                   float g, float b, float a, int screenW, int screenH) {
    if (screenW <= 0 || screenH <= 0) return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(roundedProgram_);
    glUniform4f(glGetUniformLocation(roundedProgram_, "color"), r, g, b, a);
    glUniform2f(glGetUniformLocation(roundedProgram_, "rectSize"), w, h);
    glUniform1f(glGetUniformLocation(roundedProgram_, "radius"), radius);
    glUniform1f(glGetUniformLocation(roundedProgram_, "soft"), soft);
    submitQuad(x, y, w, h, screenW, screenH);
    glDisable(GL_BLEND);
}

void TextRenderer::drawVerticalGradient(float x, float y, float w, float h, float topR, float topG,
                                        float topB, float topA, float botR, float botG, float botB,
                                        float botA, int screenW, int screenH) {
    if (screenW <= 0 || screenH <= 0) return;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(gradientProgram_);
    glUniform4f(glGetUniformLocation(gradientProgram_, "topColor"), topR, topG, topB, topA);
    glUniform4f(glGetUniformLocation(gradientProgram_, "bottomColor"), botR, botG, botB, botA);
    submitQuad(x, y, w, h, screenW, screenH);
    glDisable(GL_BLEND);
}

} // namespace geiss4pi
