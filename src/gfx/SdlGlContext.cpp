#include "gfx/SdlGlContext.h"

#include <cstdio>

namespace geiss4pi {

SdlGlContext::~SdlGlContext() { shutdown(); }

bool SdlGlContext::init(int width, int height, const std::string& title) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
#if defined(__linux__)
        // The most common cause on the appliance: kmsdrm needs to be DRM
        // master, and the running service instance already is.
        std::fprintf(stderr,
                     "Hint: if the geiss4pi service is running it owns the display; stop it first:\n"
                     "  sudo systemctl stop geiss4pi\n");
#endif
        return false;
    }

    // Disable the cursor before any window exists so SDL never arms the DRM
    // cursor plane under kmsdrm. A stale armed plane outlives the process:
    // it can flash an arrow over the bare console later, whenever vc4
    // reconfigures the HDMI output (e.g. audio starting enables infoframes).
    // Also covers a plugged/paired mouse on every platform.
    SDL_ShowCursor(SDL_DISABLE);

#if defined(__APPLE__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
#else
    // Linux desktop and Raspberry Pi appliance: genuine GLES2 (VideoCore IV /
    // vc4 on the Pi 3B+ only supports GLES2, not GLES3). On the Pi, run with
    // SDL_VIDEODRIVER=kmsdrm to render directly to a DRM/KMS plane, no X11.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
#endif

    window_ = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width,
                                height, SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (!window_) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }

    glContext_ = SDL_GL_CreateContext(window_);
    if (!glContext_) {
        std::fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        return false;
    }

    SDL_GL_SetSwapInterval(1); // vsync
    width_ = width;
    height_ = height;
    return true;
}

void SdlGlContext::swap() {
    SDL_GL_SwapWindow(window_);
    SDL_GetWindowSize(window_, &width_, &height_);
}

void SdlGlContext::shutdown() {
    if (glContext_) {
        SDL_GL_DeleteContext(glContext_);
        glContext_ = nullptr;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
}

} // namespace geiss4pi
