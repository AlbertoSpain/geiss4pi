#pragma once

// GL header shim, selected per-platform:
//  - macOS: links core-profile OpenGL entry points directly via the OpenGL
//    framework (no runtime loader needed). Apple deprecated but still ships it.
//  - Everything else (Linux desktop, Raspberry Pi): GLES2 via libGLESv2, whose
//    entry points are exported directly by the library (unlike desktop-GL core
//    profiles elsewhere), so no runtime loader is needed here either. On the
//    Pi this is driven by SDL's "kmsdrm" video driver, which renders straight
//    to a DRM/KMS plane through EGL -- no X11/desktop required (see
//    docs/architecture.md).
#if defined(__APPLE__)
#include <OpenGL/gl3.h>
#define GEISS4PI_GL_CORE 1
#else
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#define GEISS4PI_GL_CORE 0
#endif
