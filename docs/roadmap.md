# Roadmap

Development is phased so that every phase yields something runnable. Desktop (SDL
backend, macOS) is the daily driver; the Pi 3B+ has not yet been tested on real hardware
-- everything below marked "Pi: untested" compiles against the spec but needs on-device
validation (see docs/image-build.md for the manual install path).

## Phase 0 — Documentation ✅

Vision, architecture, preset schema, controls, AI director protocol, image design.

## Phase 1 — Core engine ✅ (desktop), Pi: untested

- [x] CMake project, SDL backend: desktop GL 3.3 core (macOS) / genuine GLES2 dialect
      (Linux, incl. the Pi via `SDL_VIDEODRIVER=kmsdrm` -- no X11/desktop)
- [x] Render loop with FBO ping-pong feedback
- [x] Multi-effect engine: `warp_feedback`, `particles`, `plasma`, `tunnel`, `spectrum`
      (docs/architecture.md#gfx), each with a shared `density` control
- [x] Mirror/kaleidoscope post-transform (composes with any effect)
- [x] Waveform seed pass (line / circle / dots / none) + present pass
- [ ] Automatic internal-resolution fallback on missed frame budget (currently only
      `density` is director/perf-controllable; resolution fallback not implemented)
- [ ] Validated on real Pi 3B+ hardware

## Phase 2 — Audio & analysis ✅ (desktop), Pi: untested

- [x] AudioSource interface + lock-free ring buffer
- [x] Synthetic test source (120 BPM) + SDL capture source (desktop mic/line-in)
- [x] PipeWire source (`stream.capture.sink=true` -- captures whatever plays on the
      default sink: BT A2DP, local files, USB in, all the same); compiled only when
      libpipewire-0.3 is found; **not yet run against real PipeWire on a Pi**
- [x] FFT (2048, Hann) + band features + energy normalization
- [x] Beat detection + BPM estimate
- [x] 32-bin log-spaced spectrum (feeds the `spectrum` effect)
- [x] Beat grid + song structure tracking (`MusicTracker`; feeds the L1 director)
- [x] Beat/tempo/drop accuracy test on a synthetic song (`--selftest music`)

## Phase 3 — Presets & live control ✅

- [x] Preset JSON schema v2 (`effect`, `density`, `mirror` added) + loader
- [x] 9 built-in presets covering all 5 effect types
- [x] Preset interpolation (transitions)
- [x] Keyboard live controls: presets, zoom/rotate bias, feedback, flash, palette,
      waveform mode, effect type, mirror mode, density, HUD toggle
- [ ] User preset directory + hot reload

## Phase 4 — On-screen UI & tutorial ✅ (desktop), Pi: untested

- [x] On-screen text rendering (SDL_ttf, textured-quad overlay) + always-on HUD
      (critical for a headless Pi with no attached terminal)
- [x] Overlay menu: Audio Output (HDMI/Jack/Both, Linux), Auto Director on/off,
      Show Tutorial, Close -- navigable with the same keyboard, suspends live control
      while open
- [x] Config persistence (JSON; `/var/lib/geiss4pi/` on Linux if writable, else
      `~/.config/geiss4pi/`)
- [x] First-boot tutorial (advances on any keypress; simplified vs. the original
      per-action-gated design)
- [ ] Audio *source* picker in the menu (currently launch-time only, via `--audio`)
- [ ] Resolution picker

## Phase 5 — AI director ✅ (desktop), Pi: untested

- [x] Scene-directive arbitration via SceneState's offset/override layer
- [x] L1 rule engine v2: scenes cut on drops, calm down in breakdowns, wind up through
      build-ups and otherwise change on phrase boundaries; picked by preset intensity
- [x] L2: heuristic mood classifier seam (`MoodClassifier`/`HeuristicMoodClassifier`) --
      **not a trained model yet**, biases L1's preset choice on section changes
- [x] L3: LLM HTTP client (`LlmDirector`, libcurl) -- opt-in, disabled by default,
      simplified directive schema (preset name + reason only, no timing/envelopes yet)
- [ ] Real TFLite/ONNX model for L2
- [ ] Full L3 directive schema (timing hints, parameter envelopes)

## Phase 6 — Appliance image (pi-gen stage exists, unbuilt/unvalidated end-to-end)

- [x] arm64 cross-compilation toolchain file (`cmake/toolchain-arm64.cmake`) --
      **not yet validated against a real sysroot**
- [x] Image artifact scaffold (`image/`): package list, systemd units, first-boot
      script, manual-provisioning instructions
- [x] PipeWire combined HDMI+jack sink + output-mode switching (`AudioOutput`, via
      `pactl`) -- **not yet validated on real Pi audio hardware**
- [x] Appliance self-update ("Update From Repo" menu item → `image/self-update.sh`:
      `git pull` + rebuild + `install.sh`) -- relies on RJ45+DHCP, no persistent
      network otherwise; onboard Wi-Fi disabled permanently (`dtoverlay=disable-wifi`)
- [x] pi-gen custom stage (`image/stage-geiss4pi/` + `image/build-image.sh`, Docker
      build → flashable `.img`) -- **written but not yet actually built/booted; a real
      run needs Docker started locally and takes 30–90+ min under QEMU emulation**
- [ ] Validate the built image boots and passes the checklist below on real hardware
- [ ] Read-only rootfs option
- [ ] Release validation checklist ([image-build.md](image-build.md))

## Later / ideas

- MIDI controllers (LPD8, nanoKONTROL), gamepads, phone remote (web/OSC)
- Preset sharing/community format
- Pi 5 profile with richer shaders (same architecture)
- Real particle-instancing effect (current `particles` is a procedural fragment-shader
  field, not GPU point-sprite instancing)
- More Geiss-derived overlay effects, faithfully adapted to our GLSL/feedback
  pipeline (see THIRD_PARTY_NOTICES.md): radial particle bursts ("Nuclide"),
  scrolling grid flashes, "chaser" dots, shade-bob blooms -- these composite on
  top of the warp in the original and are a lot of why it reads as richer than
  our current single-shader effects. `warp_feedback`'s per-pixel turbulence
  (added after studying the real algorithm) is the first step; these overlays
  are the natural next ones.
