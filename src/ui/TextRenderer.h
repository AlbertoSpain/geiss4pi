#pragma once

#include <string>
#include <unordered_map>

struct TTF_Font;

namespace geiss4pi {

// Text size classes for the overlay UI: Small for hints/captions, Body for
// regular text, Title for headers. Point sizes are fixed at init() (derived
// from the display height by the caller), so all layout code can treat them
// as stable for the life of the process.
enum class FontSize { Small = 0, Body = 1, Title = 2 };

// Renders on-screen text and simple shapes (flat/rounded rects, vertical
// gradients) as GL quads. Text is rasterized via SDL_ttf and cached per
// (string, size) as its own GL texture, so static UI (menus, wizard) costs
// zero rasterization per frame. Used for the opt-in HUD (docs/controls.md#hud,
// off by default -- no text during normal visualization, docs/vision.md), the
// on-screen settings menu, and the graphical first-boot setup wizard
// (docs/architecture.md#ui).
class TextRenderer {
public:
    TextRenderer() = default;
    ~TextRenderer();

    // Tries a handful of common system font paths (macOS/Debian/Raspberry Pi
    // OS), opening the base `pointSize` plus derived Small/Title sizes;
    // returns true even if no font was found (draw() becomes a silent no-op
    // in that case -- text is a nice-to-have, never a hard dependency).
    bool init(int pointSize = 20);

    // Draws `text` with its top-left corner at pixel (x, y) in a `screenW` x
    // `screenH` viewport, tinted by (r, g, b) in 0..1. Manages its own blend
    // state; safe to call between other draw calls.
    void draw(const std::string& text, float x, float y, float r, float g, float b, int screenW,
              int screenH, FontSize size = FontSize::Body);

    // Same as draw(), but horizontally centered on pixel column `centerX`.
    void drawCentered(const std::string& text, float centerX, float y, float r, float g, float b,
                       int screenW, int screenH, FontSize size = FontSize::Body);

    // Pixel size `text` would render at, without uploading anything to the GPU
    // (used to lay out centered/boxed UI before drawing).
    void measure(const std::string& text, int& outW, int& outH, FontSize size = FontSize::Body) const;

    // Recommended line advance for the given size (0 if no font loaded).
    int lineHeight(FontSize size = FontSize::Body) const;

    // Flat-color rect (dim backdrops). (x, y) is the top-left corner in
    // pixels; alpha in 0..1.
    void drawRect(float x, float y, float w, float h, float r, float g, float b, float a, int screenW,
                  int screenH);

    // Rounded rect (SDF). `radius` in pixels; `soft` is the edge falloff in
    // pixels: ~1.5 for an antialiased panel, 20-30 for a soft drop shadow.
    // radius = h/2 gives pills/circles -- cards, selection bars, progress
    // dots and shadows all come from this one primitive.
    void drawRoundedRect(float x, float y, float w, float h, float radius, float soft, float r, float g,
                         float b, float a, int screenW, int screenH);

    // Vertical two-stop gradient rect (top color -> bottom color).
    void drawVerticalGradient(float x, float y, float w, float h, float topR, float topG, float topB,
                              float topA, float botR, float botG, float botB, float botA, int screenW,
                              int screenH);

    bool available() const { return fonts_[static_cast<int>(FontSize::Body)] != nullptr; }

private:
    struct CachedText {
        unsigned tex = 0;
        int w = 0;
        int h = 0;
    };

    // Returns the cached texture for (text, size), rasterizing on first use.
    // nullptr if no font is available or rasterization failed.
    const CachedText* textureFor(const std::string& text, FontSize size);

    // Uploads a pixel-space quad (top-left origin) and issues the draw call.
    // Caller binds program/uniforms/blend state first.
    void submitQuad(float x, float y, float w, float h, int screenW, int screenH);

    TTF_Font* fonts_[3] = {nullptr, nullptr, nullptr};
    std::unordered_map<std::string, CachedText> cache_;

    unsigned quadVao_ = 0;
    unsigned quadVbo_ = 0;
    unsigned program_ = 0;
    unsigned rectProgram_ = 0;
    unsigned roundedProgram_ = 0;
    unsigned gradientProgram_ = 0;
};

} // namespace geiss4pi
