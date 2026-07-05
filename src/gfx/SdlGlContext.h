#pragma once

#include "gfx/GlContext.h"

#include <SDL.h>

namespace geiss4pi {

// Desktop/appliance backend: SDL2 window + GL context.
//  - macOS (dev): OpenGL 3.3 core (proven, direct-linked entry points).
//  - Everything else (Linux desktop, Raspberry Pi): GLES2, via SDL's regular
//    video driver on desktop or the "kmsdrm" driver on the Pi appliance
//    (renders straight to a DRM/KMS plane, no X11/desktop required). Select
//    it on the Pi with `SDL_VIDEODRIVER=kmsdrm ./geiss4pi`.
class SdlGlContext : public GlContext {
public:
    ~SdlGlContext() override;

    bool init(int width, int height, const std::string& title) override;
    void swap() override;
    void shutdown() override;
    int width() const override { return width_; }
    int height() const override { return height_; }

    // True on the GLES2 path (see class comment); selects shader dialect and
    // GL-object-model differences (no VAOs on core GLES2) in the renderer.
    bool usesGLES() const { return usesGLES_; }

    SDL_Window* window() const { return window_; }

private:
    SDL_Window* window_ = nullptr;
    SDL_GLContext glContext_ = nullptr;
    int width_ = 0;
    int height_ = 0;
#if defined(__APPLE__)
    bool usesGLES_ = false;
#else
    bool usesGLES_ = true;
#endif
};

} // namespace geiss4pi
