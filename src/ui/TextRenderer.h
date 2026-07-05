#pragma once

#include <string>

struct TTF_Font;

namespace geiss4pi {

// Renders on-screen text (and simple flat-color rects) as GL quads. Text is
// rasterized via SDL_ttf into a glyph atlas per string (cached; only
// re-rasterized when the text changes). Used for the opt-in HUD
// (docs/controls.md#hud, off by default -- no text during normal
// visualization, docs/vision.md), the on-screen settings menu, and the
// graphical first-boot setup wizard (docs/architecture.md#ui).
class TextRenderer {
public:
    TextRenderer() = default;
    ~TextRenderer();

    // Tries a handful of common system font paths (macOS/Debian/Raspberry Pi
    // OS); returns true even if no font was found (draw() becomes a silent
    // no-op in that case -- text is a nice-to-have, never a hard dependency).
    bool init(int pointSize = 20);

    // Draws `text` with its top-left corner at pixel (x, y) in a `screenW` x
    // `screenH` viewport, tinted by (r, g, b) in 0..1. Manages its own blend
    // state; safe to call between other draw calls.
    void draw(const std::string& text, float x, float y, float r, float g, float b, int screenW,
              int screenH);

    // Same as draw(), but horizontally centered on pixel column `centerX`.
    void drawCentered(const std::string& text, float centerX, float y, float r, float g, float b,
                       int screenW, int screenH);

    // Pixel size `text` would render at, without uploading anything to the GPU
    // (used to lay out centered/boxed UI before drawing).
    void measure(const std::string& text, int& outW, int& outH) const;

    // Flat-color rect (dim backdrops, panels, accent bars, progress dots).
    // (x, y) is the top-left corner in pixels; alpha in 0..1.
    void drawRect(float x, float y, float w, float h, float r, float g, float b, float a, int screenW,
                  int screenH);

    bool available() const { return font_ != nullptr; }

private:
    void rebuildTexture(const std::string& text);

    TTF_Font* font_ = nullptr;
    unsigned tex_ = 0;
    int texW_ = 0;
    int texH_ = 0;
    std::string lastText_;

    unsigned quadVao_ = 0;
    unsigned quadVbo_ = 0;
    unsigned program_ = 0;
    unsigned rectProgram_ = 0;
};

} // namespace geiss4pi
