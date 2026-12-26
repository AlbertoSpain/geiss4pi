# Architecture

## Overview

```
┌────────────────────────────────────────────────────────────────────┐
│                            geiss4pi                                │
│                                                                    │
│  Audio thread                Main thread (60 fps)                  │
│  ┌──────────────┐            ┌──────────────────────────────┐      │
│  │ AudioSource  │            │  Input (keyboard)            │      │
│  │ (PipeWire /  │            │    │                         │      │
│  │  SDL / synth)│            │    ▼                         │      │
│  └──────┬───────┘            │  UI overlay / live controls  │      │
│         │ ring buffer        │    │                         │      │
│         ▼                    │    ▼                         │      │
│  ┌──────────────┐  Musical-  │  Director (L1/L2/L3)         │      │
│  │ Analyzer     │──State────►│    │                         │      │
│  │ FFT/beat/BPM │  (atomic)  │    ▼                         │      │
│  └──────────────┘            │  SceneState (interpolated)   │      │
│                              │    │                         │      │
│                              │    ▼                         │      │
│                              │  Renderer (GLES2 feedback)   │      │
│                              └──────────┬───────────────────┘      │
│                                         ▼                          │
│                        HDMI display  +  HDMI/jack audio out         │
│                    (independently toggled: HDMI, jack, or both)     │
└────────────────────────────────────────────────────────────────────┘
```

Three hard boundaries keep the system modular:

1. **AudioSource → Analyzer**: raw PCM through a lock-free ring buffer.
2. **Analyzer → everyone**: an immutable `MusicalState` snapshot per frame.
3. **Director → Renderer**: a plain-data `SceneState`. The director *never* draws.

## Modules

### `src/platform` — GL context abstraction

| Backend | Target | Stack |
| --- | --- | --- |
| `SDL` | Desktop dev (macOS/Linux) | SDL2 window + GL 3.2 core (mac) / GLES2 |
| `KMS` | Raspberry Pi appliance | DRM/KMS + GBM + EGL + GLES2, no X11 (vc4 driver) |

A single `GlContext` interface: create, swap, poll events, tear down. Shaders are written
in a GLES2-compatible subset; a per-backend preamble maps GLSL dialect differences
(`#version`, `attribute/varying`, `texture2D`, `gl_FragColor`).

### `src/audio` — capture

`AudioSource` interface → mono float PCM at 44.1 kHz pushed into a ring buffer.

- `SyntheticSource` (all platforms): 120 BPM kick + noise, for development and demos.
- `SdlCaptureSource` (desktop): default capture device via SDL2.
- `PipeWireSource` (Pi): captures the monitor of the default sink, so *anything* that
  plays on the Pi (Bluetooth A2DP sink, local player, USB in routed through PipeWire)
  is visualized. Selecting sources is a UI concern, implemented by switching PipeWire
  targets — the engine never cares where audio comes from.

Audio *output* routing (HDMI / 3.5mm jack / both simultaneously) is a first-class,
independently configurable setting from the first Pi-targeted release — see
[image-build.md](image-build.md#audio-routing-model). It is implemented once, at the
PipeWire graph level, not per-source, so it applies regardless of which input is active.

### `src/analysis` — DSP

Runs where samples arrive (audio thread) or per-frame on the main thread; cheap either way.

- Hann-windowed 2048-point radix-2 FFT (own implementation; ~0.1 ms on Cortex-A53).
- Features per frame: `bass` (20–250 Hz), `mid` (250–2000 Hz), `treble` (2–8 kHz),
  broadband `energy`, all smoothed and normalized against running averages.
- Beat grid, bars and song structure (breakdowns, build-ups, drops, sections):
  `MusicTracker`, see [ai-director.md](ai-director.md#how-it-hears-music-srcanalysismusictrackercpp).
- Published as `MusicalState` — a small POD struct, written atomically (seq-lock),
  read by director + renderer each frame. Waveform samples for drawing are read
  separately from the ring buffer.

Future (L2): a mood/genre TFLite classifier fed by aggregated features every few seconds
(see [ai-director.md](ai-director.md)).

### `src/scene` — presets and state

- `Preset`: deserialized from JSON ([presets.md](presets.md)); a named bundle of
  warp/feedback/waveform/palette/beat-response parameters.
- `SceneState`: the *live* parameter set consumed by the renderer. It results from:
  `active preset` ⊕ `live keyboard offsets` ⊕ `beat modulation` ⊕ `director directives`,
  with parameter-space interpolation on preset changes (no hard cuts unless asked).

### `src/director` — the brain (L1 → L3)

See [ai-director.md](ai-director.md). All levels ultimately just call `SceneState`
methods (preset switch, density) -- the same surface manual input uses. L1
(`Director`) is a rule engine that always runs; L2 (`MoodClassifier`, currently a
heuristic placeholder) biases L1's preset choice; L3 (`LlmDirector`, opt-in, disabled
by default) is a background HTTP client that can also request a preset switch. Auto
mode can be toggled live (`A`); manual keyboard input is never overridden by L2/L3.

### `src/gfx` — renderer

A multi-effect engine: five interchangeable shader "families" (`EffectType` --
`warp_feedback`, `particles`, `plasma`, `tunnel`, `spectrum`; see docs/presets.md#effect)
all share one fullscreen-quad pipeline and uniform interface, so switching between them
never changes the pipeline shape. Per frame:

1. **Effect pass**: draw a fullscreen quad into FBO *curr* using the active effect's
   fragment shader, which samples FBO *prev* (feedback) and/or generates content
   procedurally, modulated by audio uniforms (bass/mid/treble/energy/beat impulse) and
   `density`. The classic Geiss warp (`warp_feedback`) is one instance of this: polar
   zoom/rotate/swirl/wobble sampling of *prev*, multiplied by a feedback decay factor --
   the GPU equivalent of Geiss's precomputed warp maps + bilinear sampling (the texture
   unit does the bilinear filtering for free). A shared `foldUv()` applies the
   mirror/kaleidoscope post-transform before any effect samples/computes anything.
2. **Seed pass**: draw the audio waveform (line/circle/dots, additive blending, palette
   color) into *curr*, unless the preset disables it (`waveform.mode: "none"`).
3. **Flash pass**: additive fullscreen white quad on beat impulses.
4. **Present pass**: blit *curr* to the screen.
5. Swap *prev* ↔ *curr*.

**Two GLSL dialects, chosen at compile time per platform** (`src/gfx/Shaders.h`,
`GlHeaders.h`): GLSL 330 core on macOS (desktop dev), and genuine GLSL ES 100 on Linux/
the Pi -- VideoCore IV's `vc4` driver is GLES2-only, not GLES3, so this isn't a
simplification, it's the real target dialect. Each shader exists in both forms; there is
no runtime branching on GL entry points (`#if GEISS4PI_GL_CORE` gates VAO usage and
texture-format enums that differ between the two headers). The Pi target renders via
SDL's `kmsdrm` video driver rather than a hand-written DRM/GBM/EGL backend -- it renders
directly to a DRM/KMS plane with no X11/desktop, so it meets the same "no desktop"
requirement with far less code; keyboard input also comes through SDL's own
evdev/libinput handling, unchanged.

Internal render resolution is decoupled from display resolution -- a lever for hitting
60 fps on VideoCore IV that isn't wired up to automatic fallback yet (`density` is the
first perf lever the director already uses; see docs/roadmap.md).

### `src/control` — input

SDL keyboard events, normalized to `ControlAction` ([controls.md](controls.md)). Same
code path on desktop and the Pi (SDL's kmsdrm driver still pumps evdev/libinput events
through the normal SDL event queue). While the on-screen overlay is open, all keys route
to it instead of the scene (`ControlHandler` checks `Overlay::isOpen()`). Deliberately
extensible: MIDI/gamepad/OSC backends can emit the same `ControlAction`s later.

### `src/ui` — on-screen menu, setup wizard, text, config (Phase 4)

- `TextRenderer`: rasterizes strings via SDL_ttf into a GL texture (regenerated only
  when the text changes) and draws them as alpha-blended textured quads/rects. Tries a
  handful of common system font paths; silently disables on-screen text (never fatal)
  if none are found.
- `Overlay`: owns two *mutually exclusive, full-takeover-vs-pause-style* screens,
  never blended with each other:
  - the **first-boot setup wizard** (`renderSetup`) -- a dedicated screen, modeled on
    RetroPie/EmulationStation's first-run config UI, that mixes configuration steps
    (Audio Output, Auto Director -- interactive, Left/Right + Enter) with plain
    explanation steps (any key advances). While it's active, `main.cpp` skips
    rendering the live visualizer entirely for that frame -- this is not a dimmed
    overlay on top of the visualization, it is its own screen;
  - the **settings menu** (`renderMenu`, `Esc`) -- a lighter pause-style overlay drawn
    on top of the (still-rendered, dimmed) live visualizer, for quick in-session
    changes without leaving the visual experience.
- `Config`: persisted JSON settings (`/var/lib/geiss4pi/config.json` on Linux if
  writable, else `~/.config/geiss4pi/config.json`) -- first-boot flag, audio output
  mode, auto-director on/off, L3 endpoint/API key.
- The opt-in HUD (`Tab`, off by default -- preset, effect, bpm, energy, density, auto
  mode) is drawn the same way, independent of the menu/wizard.

## Threading model

| Thread | Work | Rate |
| --- | --- | --- |
| Audio | capture callback → ring buffer (+ analysis) | device-driven (~10 ms chunks) |
| Main | input → director → scene → render → swap | vsync, 60 fps |
| Director L3 (optional) | HTTP to LLM, applies directives via queue | every ~10–30 s |

No locks in the frame path: ring buffer is SPSC lock-free; `MusicalState` uses a seqlock;
L3 directives arrive through an MPSC queue drained once per frame.

## Performance budget (Pi 3B+, 1080p target)

| Stage | Budget |
| --- | --- |
| Warp + seed + present (GPU) | ≤ 12 ms |
| FFT + features (CPU) | ≤ 1 ms |
| Director L1 (CPU) | ≤ 0.5 ms |
| Everything else | ≤ 2 ms |

If the GPU misses budget at 1080p, drop internal render resolution first (720p → 540p),
then reduce effect complexity. FPS is measured continuously; the fallback is automatic.

## Repository layout

```
docs/            design documents
presets/         built-in JSON presets (9, covering all 5 effect types)
cmake/           toolchain-arm64.cmake (cross-compilation, not yet validated)
src/
  audio/         AudioSource impls (Synthetic, SdlCapture, PipeWire), RingBuffer, AudioOutput
  analysis/      FFT, features, MusicTracker (beat grid, structure), Analyzer
  scene/         Preset (schema v2), SceneState, interpolation
  director/      Director (L1), MoodClassifier (L2 seam), LlmDirector (L3)
  gfx/           GlContext/SdlGlContext, Shaders.h (dual dialect), Renderer (multi-effect)
  control/       ControlHandler: SDL keys -> ControlAction
  ui/            TextRenderer, Overlay (setup wizard + settings menu), Config (persisted settings)
image/           appliance image scaffold (packages, systemd units, first-boot script)
```
