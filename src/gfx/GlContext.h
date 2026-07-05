#pragma once

#include <string>

namespace geiss4pi {

// Abstraction over window + GL context creation, so the renderer/engine code
// stays backend-agnostic (SDL on desktop today; KMS/DRM/GBM/EGL on the Pi later).
class GlContext {
public:
    virtual ~GlContext() = default;
    virtual bool init(int width, int height, const std::string& title) = 0;
    virtual void swap() = 0;
    virtual void shutdown() = 0;
    virtual int width() const = 0;
    virtual int height() const = 0;
};

} // namespace geiss4pi
