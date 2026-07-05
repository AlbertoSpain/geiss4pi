#include "ui/TextRenderer.h"
#include "gfx/GlHeaders.h"
#include "gfx/Shaders.h"

#include <SDL.h>
#include <SDL_ttf.h>

#include <cstdio>

namespace geiss4pi {

namespace {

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
    if (font_) TTF_CloseFont(font_);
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
        "/System/Library/Fonts/Supplemental/Andale Mono.ttf", // macOS
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", // Debian / Raspberry Pi OS
        "/usr/share/fonts/truetype/freefont/FreeMono.ttf",
        "/usr/share/fonts/TTF/DejaVuSansMono.ttf",
    };
    for (const char* path : candidates) {
        font_ = TTF_OpenFont(path, pointSize);
        if (font_) break;
    }
    if (!font_) {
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

    const std::string& vert = shaders::kQuadVertCore;
    const std::string& frag = shaders::kTextFragCore;
#if GEISS4PI_GL_CORE
    program_ = linkProgram(vert.c_str(), frag.c_str());
    rectProgram_ = linkProgram(shaders::kQuadVertCore.c_str(), shaders::kColorFragCore.c_str());
#else
    program_ = linkProgram(shaders::kQuadVertES.c_str(), shaders::kTextFragES.c_str());
    rectProgram_ = linkProgram(shaders::kQuadVertES.c_str(), shaders::kColorFragES.c_str());
#endif

    glGenTextures(1, &tex_);
    return true;
}

void TextRenderer::rebuildTexture(const std::string& text) {
    lastText_ = text;
    SDL_Color white{255, 255, 255, 255};
    SDL_Surface* surf = TTF_RenderUTF8_Blended(font_, text.empty() ? " " : text.c_str(), white);
    if (!surf) return;

    SDL_Surface* rgba = SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_RGBA32, 0);
    SDL_FreeSurface(surf);
    if (!rgba) return;

    texW_ = rgba->w;
    texH_ = rgba->h;
    glBindTexture(GL_TEXTURE_2D, tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, texW_, texH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba->pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    SDL_FreeSurface(rgba);
}

void TextRenderer::draw(const std::string& text, float x, float y, float r, float g, float b, int screenW,
                         int screenH) {
    if (!font_ || screenW <= 0 || screenH <= 0) return;
    if (text != lastText_) rebuildTexture(text);
    if (texW_ == 0 || texH_ == 0) return;

    // Pixel rect -> NDC quad (top-left origin, y grows down like screen coords).
    float x0 = (x / screenW) * 2.f - 1.f;
    float y0 = 1.f - (y / screenH) * 2.f;
    float x1 = ((x + texW_) / screenW) * 2.f - 1.f;
    float y1 = 1.f - ((y + texH_) / screenH) * 2.f;

    // uv.y=0 must land on the TOP row of the rasterized text (row 0 of the
    // SDL surface), which is y0 (the higher/top NDC coordinate) -- not y1.
    // Getting this backwards renders every bit of on-screen text upside down.
    float quad[] = {
        x0, y0, 0.f, 0.f, x1, y0, 1.f, 0.f, x1, y1, 1.f, 1.f,
        x0, y0, 0.f, 0.f, x1, y1, 1.f, 1.f, x0, y1, 0.f, 1.f,
    };

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(program_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glUniform1i(glGetUniformLocation(program_, "tex"), 0);
    glUniform3f(glGetUniformLocation(program_, "tint"), r, g, b);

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

    glDisable(GL_BLEND);
}

void TextRenderer::drawCentered(const std::string& text, float centerX, float y, float r, float g, float b,
                                 int screenW, int screenH) {
    if (!font_) return;
    if (text != lastText_) rebuildTexture(text);
    draw(text, centerX - static_cast<float>(texW_) / 2.f, y, r, g, b, screenW, screenH);
}

void TextRenderer::measure(const std::string& text, int& outW, int& outH) const {
    outW = 0;
    outH = 0;
    if (!font_) return;
    TTF_SizeUTF8(font_, text.empty() ? " " : text.c_str(), &outW, &outH);
}

void TextRenderer::drawRect(float x, float y, float w, float h, float r, float g, float b, float a,
                            int screenW, int screenH) {
    if (screenW <= 0 || screenH <= 0) return;

    float x0 = (x / screenW) * 2.f - 1.f;
    float y0 = 1.f - (y / screenH) * 2.f;
    float x1 = ((x + w) / screenW) * 2.f - 1.f;
    float y1 = 1.f - ((y + h) / screenH) * 2.f;

    float quad[] = {
        x0, y0, 0.f, 0.f, x1, y0, 1.f, 0.f, x1, y1, 1.f, 1.f,
        x0, y0, 0.f, 0.f, x1, y1, 1.f, 1.f, x0, y1, 0.f, 1.f,
    };

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(rectProgram_);
    glUniform4f(glGetUniformLocation(rectProgram_, "color"), r, g, b, a);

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

    glDisable(GL_BLEND);
}

} // namespace geiss4pi
