cmake_minimum_required(VERSION 3.16)
project(geiss4pi CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Without this a plain `cmake -B build` compiles at -O0, which is what the Pi
# was running. FORCE also upgrades existing build trees (cached empty value) on
# their next build, so "Update From Repo" picks it up without a reconfigure.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type (Release, RelWithDebInfo, Debug)" FORCE)
endif()

# GEISS4PI_PLATFORM selects the platform backend:
#   SDL - desktop development backend (macOS/Linux), default.
#   KMS - Raspberry Pi appliance backend (DRM/KMS + GBM + EGL + GLES2), not yet implemented.
set(GEISS4PI_PLATFORM "SDL" CACHE STRING "Target platform backend: SDL or KMS")

if(NOT GEISS4PI_PLATFORM STREQUAL "SDL")
  message(FATAL_ERROR "Only GEISS4PI_PLATFORM=SDL is implemented so far (see docs/roadmap.md).")
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(SDL2_TTF REQUIRED SDL2_ttf)
pkg_check_modules(PIPEWIRE QUIET libpipewire-0.3)
pkg_check_modules(CURL REQUIRED libcurl)

add_executable(geiss4pi
  src/main.cpp
  src/audio/SyntheticSource.cpp
  src/audio/SdlCaptureSource.cpp
  src/audio/AudioOutput.cpp
  src/analysis/Fft.cpp
  src/analysis/Analyzer.cpp
  src/analysis/MusicTracker.cpp
  src/scene/Expression.cpp
  src/scene/Preset.cpp
  src/scene/SceneState.cpp
  src/director/Director.cpp
  src/director/LlmDirector.cpp
  src/gfx/SdlGlContext.cpp
  src/gfx/Renderer.cpp
  src/control/Control.cpp
  src/ui/TextRenderer.cpp
  src/ui/Config.cpp
  src/ui/Overlay.cpp
)

if(PIPEWIRE_FOUND)
  message(STATUS "PipeWire found (${PIPEWIRE_VERSION}) -- building PipeWireSource (Pi audio capture)")
  target_sources(geiss4pi PRIVATE src/audio/PipeWireSource.cpp)
  target_include_directories(geiss4pi PRIVATE ${PIPEWIRE_INCLUDE_DIRS})
  target_link_directories(geiss4pi PRIVATE ${PIPEWIRE_LIBRARY_DIRS})
  target_link_libraries(geiss4pi PRIVATE ${PIPEWIRE_LIBRARIES})
  target_compile_options(geiss4pi PRIVATE ${PIPEWIRE_CFLAGS_OTHER})
  target_compile_definitions(geiss4pi PRIVATE GEISS4PI_HAVE_PIPEWIRE=1)
else()
  message(STATUS "PipeWire not found -- Pi sink-monitor capture unavailable (synthetic/SDL capture only)")
endif()

target_include_directories(geiss4pi PRIVATE
  include
  src
  third_party
  ${SDL2_INCLUDE_DIRS}
  ${SDL2_TTF_INCLUDE_DIRS}
  ${CURL_INCLUDE_DIRS}
)

target_link_directories(geiss4pi PRIVATE ${SDL2_LIBRARY_DIRS} ${SDL2_TTF_LIBRARY_DIRS} ${CURL_LIBRARY_DIRS})
target_link_libraries(geiss4pi PRIVATE ${SDL2_LIBRARIES} ${SDL2_TTF_LIBRARIES} ${CURL_LIBRARIES})
target_compile_options(geiss4pi PRIVATE ${SDL2_CFLAGS_OTHER} ${SDL2_TTF_CFLAGS_OTHER} ${CURL_CFLAGS_OTHER})

if(APPLE)
  target_link_libraries(geiss4pi PRIVATE "-framework OpenGL")
  # macOS deprecated OpenGL in 10.14; we intentionally still target it for the
  # desktop dev backend (see docs/roadmap.md), so silence the noisy warnings.
  target_compile_definitions(geiss4pi PRIVATE GL_SILENCE_DEPRECATION)
else()
  # Linux desktop and Raspberry Pi appliance: genuine GLES2 (see
  # src/gfx/GlHeaders.h). libGLESv2's entry points are exported directly, no
  # loader needed. On the Pi, run with SDL_VIDEODRIVER=kmsdrm (no X11).
  find_library(GLES2_LIBRARY GLESv2 REQUIRED)
  find_library(EGL_LIBRARY EGL REQUIRED)
  target_link_libraries(geiss4pi PRIVATE ${GLES2_LIBRARY} ${EGL_LIBRARY})
endif()

target_compile_definitions(geiss4pi PRIVATE GEISS4PI_PLATFORM_SDL=1)
