# Work plan — Pi quality revival (Line A) + Desktop app (Line B)

This plan is written to be executed task-by-task by a coding agent with no prior
context. Read this whole file once, then execute tasks in order. Each task has a
**Goal**, the **Files** it touches, precise **Steps**, and **Acceptance** criteria
that must pass before moving on.

## Context primer (read first)

geiss4pi is an audio-reactive visualizer inspired by the classic Geiss Winamp plugin
(now open source: github.com/geissomatik/geiss, BSD-3-Clause — faithful ports of its
techniques are allowed, see THIRD_PARTY_NOTICES.md). Architecture (docs/architecture.md):

```
AudioSource (synth / SDL capture / PipeWire) → RingBuffer → Analyzer (FFT, beats)
  → MusicalState → Director → SceneState (presets) → Renderer (GL feedback loop) → screen
```

Key facts the tasks below depend on:

- **Two GL dialects, always kept in sync.** `src/gfx/Shaders.h` holds every shader
  twice: `*Core` (GLSL 330, `GEISS4PI_GL_CORE == 1`, currently macOS only) and `*ES`
  (GLSL ES 100, everything else, including the Pi 3B+ whose VideoCore IV is
  GLES2-only). Any shader change must be made to BOTH dialects.
- **Feedback loop**: `Renderer` ping-pongs two RGBA8 FBOs at a fixed *internal*
  resolution (`Renderer::init`), then a "present" pass blits to the window at
  *display* resolution. Effect shaders sample `prevTex` (last frame) and multiply by
  a `feedback` factor to create trails.
- **Line A targets the Raspberry Pi 3B+ appliance** (Bluetooth A2DP in → HDMI out,
  boots straight into the visualizer). Line A tasks are developed and smoke-tested on
  the desktop build; final validation on real Pi hardware is a manual step (A6).
- **Line B turns the same engine into a standalone desktop app** for Windows and
  macOS that visualizes *whatever the system is playing* (Spotify, Music, Mixxx…)
  and can go fullscreen on a second display/projector. It is NOT a Winamp plugin and
  NOT a literal port of the original Win32 code — we evolve this codebase.

### Ground rules for the executing agent

1. **Build & run after every task**: `cmake -B build -DGEISS4PI_PLATFORM=SDL && cmake --build build -j`
   then `./build/geiss4pi --audio synth`. The app must start, animate, and respond to
   keys `1`-`9`, `E`, `Tab`, `Esc` before you may mark a task done.
2. **Both shader dialects** — never change a `*Core` shader without the matching `*ES`
   change (and vice versa). ES 100 has no `texture()`, use `texture2D()`; no
   `in/out`, use `attribute/varying`; fragment shaders need
   `precision mediump float;` (already in `kPreambleFragES`).
3. **One commit per task**, message prefixed with the task id, e.g.
   `A2: fix feedback trail quantization freeze`. Do not batch tasks into one commit.
4. **Don't touch** `src/director/`, `src/analysis/`, `image/`, or preset semantics
   unless the task explicitly says so. No drive-by refactors or reformatting.
5. If an acceptance criterion cannot be met, stop and report what you observed
   instead of working around it silently.
6. Docs: when a task changes user-visible behavior (flags, keys, defaults), update
   README.md and the relevant `docs/*.md` in the same commit.

---

# Line A — Pi appliance: make it look good and prove the Pi can do it

Root cause analysis (2026-07-26 review): the Pi 3B+ hardware is NOT the blocker —
the original Geiss ran at 320×240 in software on late-90s CPUs. The observed "poor
quality" has four concrete causes, each fixed by a task below: (A2) 8-bit feedback
quantization freezes trails into a permanent gray wash; (A3) non-integer bilinear
upscale 854×480→1080p looks mushy; (A4) waveform relies on `glLineWidth`, which the
Pi's vc4 driver may clamp to 1px; (A5) the effects are visually poorer than the
original because Geiss composits overlay effects on top of the warp and we don't.
(A1) adds the instrumentation to measure all of it.

## A1 — Frame-time instrumentation (do this first)

**Goal**: an FPS/frame-time readout so every later change is measurable, on desktop
and on the Pi over SSH.

**Files**: `src/main.cpp`, `docs/testing-on-pi.md` (update the "Performance check"
section), README.md controls line if needed.

**Steps**:
1. In the main loop in `src/main.cpp` (the `while (running)` loop, around line 294),
   after `dt` is computed, maintain:
   - `float frameMsEma` — exponential moving average of `dt * 1000.f`, initialized
     to `16.7f`, updated as `frameMsEma = frameMsEma * 0.95f + dtMs * 0.05f;`
   - `float worstMs` — max `dtMs` seen since the last perf print, reset after printing.
2. Extend the HUD (the `control.hudVisible()` block, `main.cpp:335`): append to
   `buf2`: `  fps: %.0f (%.1f ms)` using `1000.f / frameMsEma` and `frameMsEma`.
3. Independently of HUD visibility, print one line to stdout every 5 seconds:
   `[perf] avg=%.1fms (%.0f fps) worst=%.1fms\n` — this is what gets read over SSH
   on the Pi. Use a `float perfTimer` accumulator like the existing `hudTimer`.
4. Skip perf accounting for frames where the setup wizard is active (the
   `overlay.isSetupActive()` branch `continue`s before rendering).

**Acceptance**: run `./build/geiss4pi --audio synth`; `Tab` shows `fps: 60 (16.7 ms)`
(±few fps, vsync-locked); stdout shows a `[perf]` line every 5 s.

## A2 — Fix feedback-trail quantization freeze (biggest visual win)

**Goal**: trails must decay fully to black. Today every effect computes
`prevColor * feedback` (feedback ∈ 0.90–0.99) into an 8-bit FBO; for any channel
value v ≤ ~25/255, `round(v * 0.98) == v`, so trails decay to a dim gray and freeze
there forever, accumulating into the muddy wash seen on real hardware.

**Files**: `src/gfx/Shaders.h`, `src/main.cpp` (self-test), `src/gfx/Renderer.h`/`.cpp`
(only if needed for the self-test readback).

**Steps**:
1. In `Shaders.h`, add a shared dialect-agnostic snippet next to `kHashFn`:
   ```c++
   // Multiplicative feedback decay with a subtractive floor. Pure multiplication
   // in an 8-bit target never reaches black (round(v*fb)==v for small v), which
   // freezes trails into a permanent dim wash. Subtracting ~1 LSB per frame
   // guarantees full decay to 0 within a few seconds.
   inline const char* kDecayFn = R"GLSL(
   vec3 decayColor(vec3 c, float fb) {
       return max(c * fb - vec3(1.0 / 255.0), vec3(0.0));
   }
   )GLSL";
   ```
2. Concatenate `kDecayFn` into every effect shader that uses `feedback`
   (all five, both dialects — they are built by string concatenation like
   `kMirrorFn`/`kHashFn` already are) and replace each feedback multiplication:
   - `warp_feedback` (Core `Shaders.h:241` / ES `:263`): replace
     `fragColor = vec4(col * enhancedFeedback, 1.0);` with
     `fragColor = vec4(decayColor(col, enhancedFeedback), 1.0);` (ES: `gl_FragColor`).
   - `particles`: `vec3 prevCol = texture(prevTex, uv).rgb * feedback;` →
     `vec3 prevCol = decayColor(texture(prevTex, uv).rgb, feedback);`
   - `plasma`: `... * (feedback * 0.9)` → `decayColor(..., feedback * 0.9)`
   - `tunnel`: `... * feedback` → `decayColor(..., feedback)`
   - `spectrum`: `... * feedback * 0.8` → `decayColor(..., feedback * 0.8)`
3. Add an automated self-test so this never regresses. In `main.cpp`, support
   `--selftest decay`: after renderer init, build a `RenderParams` with
   `effect = 0` (warp_feedback), `waveformMode = 3` (no waveform), `flash = 0`,
   `feedback = 0.99`, zoom/rotate/etc. at preset defaults. Render frame 0 with
   `flash = 1.0` (white pulse enters the feedback loop via… note: flash is drawn
   post-present, so instead seed the loop by rendering ONE frame with
   `waveformMode = 0` and a loud synthetic waveform vector of 512 samples at ±0.9,
   then 600 frames with `waveformMode = 3`). After the 600 frames, bind the current
   feedback FBO (add a small accessor to `Renderer` if needed, e.g.
   `unsigned currentFboForTests() const`), `glReadPixels` the full internal
   resolution RGBA, and PASS iff every byte of R,G,B is 0. Print
   `selftest decay: PASS` / `FAIL (max residual = N)` and exit with code 0/1.
   Keep the self-test code path free of SDL event pumping except one poll per frame.
4. Tuning note (do not skip the constant): `1.0/255.0` is the default; if trails
   feel too short on visual inspection, `0.5/255.0` is acceptable — but then the
   self-test frame count must double.

**Acceptance**: (a) `./build/geiss4pi --selftest decay` prints PASS, exit 0;
(b) visually: run normally, press `F` a few times, stop watching for ~10 s — the
background must return to pure black (check by eye in a dark room or screenshot
pixel-peep), no frozen gray ghosting.

## A3 — Integer-scale internal resolution + sharp present

**Goal**: stop rendering at 854×480 and bilinear-stretching to 1080p. Derive the
internal resolution from the actual display mode so the upscale is an exact integer
factor, and present with NEAREST filtering when it is.

**Files**: `src/main.cpp`, `src/gfx/Renderer.cpp`/`.h`, `docs/testing-on-pi.md`
(troubleshooting row about 854×480), README.md (`--quality` doc).

**Steps**:
1. In `main.cpp`, move the internal-resolution decision to AFTER
   `glContext.init(...)` succeeds, and base it on the real window size
   (`glContext.width()/height()` — under kmsdrm on the Pi, SDL makes the window
   fullscreen at the display's mode regardless of the requested 1280×720):
   - `high`   → internal = display size, capped at 1920×1080.
   - `medium` → internal = display / 2 (integer division), each dimension rounded
     down to a multiple of 4.
   - `low`    → internal = display / 3, rounded down to a multiple of 4.
   Keep the same defaults (`high` on `GEISS4PI_GL_CORE`, `medium` otherwise). Print
   the chosen internal AND display resolution:
   `Internal render resolution: %dx%d (%s) → display %dx%d`.
2. In `Renderer::renderFrame` present pass (`Renderer.cpp:306`), when
   `displayW_ % internalW_ == 0 && displayH_ % internalH_ == 0 && displayW_ > internalW_`,
   set the presented texture's `GL_TEXTURE_MAG_FILTER` to `GL_NEAREST` before
   `drawFullscreenQuad()` and restore `GL_LINEAR` right after (the same texture is
   sampled with LINEAR by the next frame's warp pass, so the restore is mandatory).
   Cache the boolean at `resize()` time instead of computing it per frame, and log
   once when it flips: `Present filter: nearest (integer %dx scale)` / `linear`.
3. Windowed desktop runs get non-integer sizes as the user drags the window — that
   is fine, the check in step 2 handles it dynamically via `resize()`.

**Acceptance**: on a 1080p display with `--quality medium`, stdout shows internal
960×540 and `Present filter: nearest (integer 2x scale)`; visuals look noticeably
crisper than before (pixel edges, not blur). `--quality high/low` still work; window
resizing on desktop doesn't crash and keeps rendering.

**Amended after hardware testing**: the NEAREST integer-scale path was removed —
on the real appliance, sharp pixel blocks read as *low quality* while a soft
bilinear blur reads as intentional, and taste feedback was explicit: lower
resolution is acceptable *as long as it blurs, never pixelates*. The present
pass now always upscales with bilinear filtering, and `quality` became a
persistent `config.json` key (the appliance service runs with no CLI args;
`--quality` still overrides for one run). This makes `low` the recommended
setting on the 3B+ whenever GPU/CPU load threatens the audio pipeline.

## A4 — Waveform thickness without glLineWidth

**Goal**: `glLineWidth(params.waveformThickness)` (`Renderer.cpp:296`) silently
degrades to 1px hairlines on drivers that don't support wide lines (GLES2 only
guarantees width 1; the Pi's vc4 is a likely offender). Replace the line-strip with
a triangle-strip ribbon; give point mode a real size.

**Files**: `src/gfx/Renderer.cpp`/`.h`, `src/gfx/Shaders.h`.

**Steps**:
1. CPU side (`Renderer::renderFrame`, waveform block): after building the existing
   per-point list `(x, y, t)` (up to `kWaveformPoints`), convert it to a ribbon:
   for each point `i`, direction `d = normalize(p[i+1] - p[i])` (for the last point
   reuse the previous direction; skip degenerate zero-length segments), normal
   `n = (-d.y, d.x)`. Half-width in clip units, aspect-corrected:
   `hw = params.waveformThickness * (2.0f / internalH_) * 0.5f;`
   `offset = n * hw`, but scale the x component by `internalH_ / (float)internalW_`
   so thickness is isotropic in pixels. Emit two vertices per point:
   `p[i] + offset` and `p[i] - offset`, both with the same `t`. Draw with
   `GL_TRIANGLE_STRIP`, `2 * count` vertices.
2. For `waveformMode == 2` (dots), keep `GL_POINTS` over the original (non-ribbon)
   vertices, but make size work: in BOTH waveform vertex shaders
   (`kWaveformVertCore` / `kWaveformVertES`) add
   `uniform float pointSize;` and `gl_PointSize = pointSize;` in `main()`, set it
   to `max(2.f, params.waveformThickness * 2.f)`. On the Core path call
   `glEnable(GL_PROGRAM_POINT_SIZE)` once in `Renderer::init` (ES2 has it always on).
3. Double the waveform VBO allocation (`waveCapacity_` buffer holds
   `2 * kWaveformPoints` vertices now) in `Renderer::init`.
4. Delete the `glLineWidth` call.

**Acceptance**: on macOS, line and circle waveform modes (`V` key cycles) look at
least as thick as before and thickness visibly changes between presets with
different `waveformThickness`; dots mode shows chunky dots, not single pixels;
no GL errors on stderr.

## A5 — Geiss-style overlay effects (content richness)

**Goal**: the original Geiss reads as "richer" because it composits small overlay
effects on top of the warp (see docs/roadmap.md "Later"). Add the overlay layer with
two concrete overlays: beat-triggered radial bursts and orbiting chaser dots. They
draw additively into the feedback FBO after the waveform seed pass, so the warp
smears them into trails automatically — that's what makes this cheap and effective.

**Files**: `src/scene/Preset.h`/`.cpp` (schema v3), `src/scene/SceneState.h`/`.cpp`,
`include/geiss4pi/Types.h` (RenderParams), `src/gfx/Renderer.cpp`/`.h`,
`presets/*.json` (enable on 2–3 presets), `docs/presets.md`.

**Steps**:
1. Extend `RenderParams` (find it in `include/geiss4pi/Types.h`) with:
   ```c++
   // Overlay layer (Geiss-style composited effects, schema v3)
   bool  burstEnabled = false;   int burstCount = 32;   float burstSpeed = 0.55f;
   bool  chasersEnabled = false; int chaserCount = 8;   float chaserRadius = 0.30f;
   ```
2. Preset JSON schema v3 (`Preset.cpp` parser + `docs/presets.md`): optional object
   ```json
   "overlays": {
     "burst":   { "enabled": true, "count": 32, "speed": 0.55 },
     "chasers": { "enabled": true, "count": 8,  "radius": 0.30 }
   }
   ```
   Missing keys keep the defaults above. Follow the existing parsing style in
   `Preset::loadFromFile` (nlohmann::json, tolerant of absent fields).
3. Interpolation (`SceneState` transition code): lerp `burstSpeed` and
   `chaserRadius` like other scalar params; for `enabled`/`count` switch to the
   TARGET preset's value as soon as the transition starts (booleans/ints don't lerp).
4. Renderer: add `void drawOverlays(const RenderParams& p, float beatImpulse, float bpm, float mid, float time);`
   called inside `renderFrame` right after the waveform block, while the feedback
   FBO is still bound and additive blending (`GL_ONE, GL_ONE`) is set. Reuse the
   waveform program and vertex layout `(x, y, t)` — `t` picks the palette color.
   - **Burst**: keep a small CPU particle pool (`struct BurstParticle { vec2 pos, vel; float age, hue; }`,
     capacity 256, member of Renderer). When `p.beatImpulse > 0.6f` and at least
     0.15 s since the last spawn: spawn `burstCount` particles at screen center,
     angles evenly spaced plus a per-spawn random rotation, speed
     `burstSpeed * (0.6 + 0.8 * beatImpulse)` clip-units/s, `hue = fract(time * 0.1) + i * 0.02`.
     Each frame: integrate `pos += vel * dt`, `age += dt`, kill at `age > 1.2f`.
     Draw all live particles as `GL_POINTS`, `t = hue`, point size
     `max(2, internalH_ / 180)` fading is unnecessary (the warp feedback fades them).
     Pass `dt` in (add a parameter or compute from `time` deltas).
   - **Chasers**: `chaserCount` points at angle
     `ang_i = time * (bpm / 60.0) * 0.5 * 2π + i * 2π / chaserCount`, radius
     `chaserRadius * (1.0 + 0.35 * mid)` around screen center (remember the FBO is
     square in UV but the quad is stretched — multiply the x coordinate by
     `internalH_/(float)internalW_` for a true circle). `t = i / chaserCount`.
     Same point drawing as bursts.
   - Both draw calls go through one shared dynamic VBO (the existing wave VBO is
     fine if capacity allows; otherwise add `overlayVbo_`).
5. Enable overlays in `presets/06_warp_core.json` (burst + chasers),
   `presets/02_vortex.json` (chasers only), `presets/07_photon_storm.json` (burst
   only) with the default numbers. Do not touch the other presets.

**Acceptance**: `./build/geiss4pi --audio synth`, preset `6`: on every synthetic
beat a radial burst of colored dots explodes from the center and gets smeared into
trails by the warp; a ring of dots orbits the center. Presets `1`,`3`,`5` look
unchanged. `--selftest decay` still passes (overlays are off in that path).

## A6 — On-device validation on the Pi 3B+ (manual — Alberto, not the agent)

Follow docs/testing-on-pi.md; new since the review: watch the `[perf]` stdout lines
over SSH. Record into a new `docs/pi-perf-notes.md`: display mode, `--quality`
level, avg/worst ms per effect (cycle with `E`). Decision gate: if `medium` (now
960×540 on 1080p) holds ≥ 50 fps → ship it; if not, test `low`; if `low` also fails,
the fallback is forcing the HDMI mode to 720p (`/boot/firmware/config.txt`:
`hdmi_group=1`, `hdmi_mode=4`) and `--quality high` for 1:1 720p rendering.
Bluetooth reliability: if A2DP stutters, disable onboard Wi-Fi
(`dtoverlay=disable-wifi`) or use a USB BT dongle — the BCM43438 shares one antenna.

# A7 — Richer visuals: MilkDrop-inspired preset programmability

Context: our presets read "poor" next to the original Geiss and next to Poweramp's
visualizations — which turn out to be MilkDrop presets (Ryan Geiss's successor to
Geiss, open-sourced as projectM). Integrating projectM was ruled out (needs GLES3+;
the Pi 3B+ is GLES2-only, and it would replace our engine), but its ideas port:
what makes MilkDrop presets feel alive is that they are *programs*, not parameter
sets. Thousands of community `.milk` files (e.g. the "Cream of the Crop" pack) are
available to dissect for equation ideas. Taste constraint throughout: slow and
hypnotic, never frantic (long modulation periods, small amplitudes).

## A7.1 — Per-frame equation engine (schema v4)

1. `src/scene/Expression.{h,cpp}`: a tiny expression language compiled at preset
   load into a postfix program, evaluated per frame on a fixed stack — no parsing
   and no allocations on the render path. Variables `time dt bass mid treb energy
   beat bpm base`; functions `sin cos tan abs sqrt exp log floor fract sign pow min
   max atan2 clamp lerp`; constants `pi tau`; guarded math (no NaNs can reach the
   feedback FBO).
2. Preset schema v4: optional `"per_frame"` object mapping `zoom rotate swirl
   wobble feedback density wave_amplitude wave_brightness cycle_speed` to
   expression strings that *replace* the static value (`base` = that value, so
   `"base + ..."` modulates). Bad equations warn and degrade to static.
3. `SceneState::update()`: evaluate each side of a transition against its own
   `base`, then lerp the *results* — crossfades stay continuous. `time` advances
   scaled by Motion Speed so equations respect the global pace.
4. `--selftest expr`: headless CPU-only regression over the grammar (arithmetic,
   precedence, functions, guards, syntax-error rejection).
5. Enrich `02_vortex` (breathing swirl/zoom, mid-driven waveform), `06_warp_core`
   (slow rotation reversal, energy-driven density), `07_photon_storm` (density
   swell + bass, treble-driven palette cycling). Document in docs/presets.md.

**Acceptance**: `--selftest expr` and `--selftest decay` PASS. `--audio synth` on
preset `2`: the vortex visibly breathes over ~1 min instead of spinning uniformly;
preset `6`: tunnel rotation slowly reverses direction over ~2 min. Presets without
`per_frame` behave exactly as before.

## A7.2 — Per-frame equations for beat response and audio_mod (schema v4b)

Extend the equatable set to `beat.flash`, `beat.zoom_kick`, `beat.rotate_kick` and
let equations drive `audio_mod`-style couplings directly (deprecating nothing —
`audio_mod` stays as the simple path). **Acceptance**: a preset can express
"flash harder on beats when the track is quiet" (`flash`: `base * (1.5 - energy)`)
with no C++ change.

## A7.3 — Warp mesh with per-vertex equations

MilkDrop's second pillar: instead of one uniform warp formula, a coarse mesh
(~24×18) whose UV displacement is computed per vertex on the CPU from preset
equations (extra variables `x y rad ang`), interpolated by the GPU for free.
Enables per-preset warp *fields* (ripples from center, directional flows, radial
pinches) impossible with the current 5-uniform warp. GLES2-safe by construction.
**Acceptance**: a demo preset shows a center-out ripple warp that no uniform
combination of zoom/rotate/swirl can reproduce; `medium` quality still hits the
A6 fps gate on the Pi.

## A7.4 — Preset pack: dissect and port Cream-of-the-Crop ideas

With A7.1–A7.3 in place, write ~6 new presets (slots stay 1–9: replace the
weakest, or add a second bank behind `Shift+1..9`) translating ideas from
well-known `.milk` presets into our schema. Pure JSON work — good candidates for
iterating directly on the Pi over SSH. **Acceptance**: Alberto's ear/eye test
next to Poweramp on the same track: no longer embarrassing.

Status: first enrichment pass done — every warp_feedback preset now carries
equations (01 rising-embers drift field, 02 breathing vortex, 03 bass ripple
field, 05 breathing tunnel rotation/swirl, 09 quiet-passage flash boost), plus
06/07 per-frame modulation. Remaining: brand-new presets / second bank,
pending on-device taste iteration with real music.

## A7.5 — Event overlays: comets, smoke grids, starfield journeys

Feedback after A7.1–A7.4 on hardware: "better, but still poor — in the original
Geiss *more things happened*: missiles flying, dot grids dissolving like smoke,
and I loved when it felt like a journey with depth was starting." Smooth
modulation alone doesn't read as richness; the missing ingredient is **discrete
events** and **depth**. Three new overlay types (schema v5, `"overlays"` block),
all drawn as additive GL_POINTS into the feedback FBO so the warp gives them
trails for free — zero new shader work, GLES2-safe:

- **comets** (`count`, `speed`): bright heads cruising on gently curving paths
  (per-comet heading drift), speed breathing with `energy`; respawn from a
  random edge aimed at the interior when they leave. The "missiles".
- **grid** (`size`, `interval_s`): a dim `size`×`size` dot lattice stamped for
  exactly *one* frame every `interval_s`; afterwards it exists only in the
  feedback texture, where the warp's turbulence pulls it apart like smoke.
- **starfield** (`count`, `speed`): perspective fly-through. Stars advance with
  `z -= speed·dt·z` (constant angular speed — distant stars crawl, near ones
  rush), drawn in three depth bands (near = bigger/brighter) with 3 interpolated
  points bridging last frame's projection so streaks are continuous; speed
  scales with `energy` and beat kicks. The "journey with depth".

Presets 4 and 8 were rejected outright ("no me gustan nada") and replaced:
4 Plasma Dream → **Deep Voyage** (starfield 130 + 2 comets over a slow outward
ocean warp), 8 Analyzer → **Smoke Grid** (26×26 lattice every 5 s over an
upward-drifting per-vertex smoke field). Plasma and spectrum effects remain
reachable via the E key.

**Acceptance**: both selftests PASS; macOS screenshots show continuous star
streaks (Deep Voyage) and a lattice mid-dissolve (Smoke Grid); final judge is
Alberto's on-device test. **Status: implemented, pending hardware test.**

## A7.6 — Universal journey: every effect advances, the past dissolves as smoke

Taste feedback: the journey feel (advancing forward, what's behind boiling
away like smoke) should happen in *every* effect, the center should wander,
and the waveform should visibly move with the music ("at screen scale there's
too little undulation").

- **Shared `journeyUv()` resample** (`src/gfx/Shaders.h`, kJourneyFn): all five
  effects now sample their previous frame through the same transform — a
  slowly wandering center (two-tone Lissajous, incommensurate frequencies),
  the preset's `zoom`/`rotate` as gentle forward advance, and smoke turbulence
  scaled by `wobble` and treble. Before this, particles/plasma/tunnel/spectrum
  decayed their trails *in place* (no motion, no dissolve). The warp effect
  layers its richer swirl/wobble field on the same `journeyCenter()`, so
  switching effects never jumps.
- **Wider center wander**: the Lissajous gained a second, slower harmonic
  (±9% of the screen combined vs ±6% before) so the drift is felt, not just
  measurable.
- **Global wave↔music coupling** (`SceneState.cpp`): waveform amplitude is
  multiplied by `0.6 + energy + 0.3·beat` — quiet passages ~0.6x, loud ~1.6x
  with a push on beats. Per-frame `wave_amplitude` equations can still
  override per preset.
- Presets 06 (tunnel) / 07 (particles) tuned to ride the journey: outward
  zoom (0.993/0.991), turbulence wobble (0.25/0.3), `bass_to_zoom` 0.15.

**Status: implemented, verified on macOS (selftests + screenshot), pending
hardware taste test.**

---

# Line B — Desktop app: Windows & macOS system-audio visualizer

Target: a standalone executable that (1) captures whatever the OS is playing —
Spotify, Music, Mixxx, a browser — with no plugin and no audio re-routing by the
user, and (2) renders fullscreen on any chosen display (projector). The engine,
presets, controls, director and analyzer are reused unchanged; the work is audio
capture backends, Windows build support, display management, and packaging.

Order: B1 → B2 (Windows-machine work), B3 → B4 → B5 (mac-machine work; B4 also
benefits Windows). B1/B2 require a Windows machine or CI; if none is available,
implement them anyway (code compiles behind `#ifdef _WIN32`), mark the runtime
acceptance as "pending Windows hardware", and verify the macOS/Linux build still
builds and runs after every change.

## B1 — Windows build support

**Goal**: the project builds and runs on Windows 10/11 with MSVC 2022 + vcpkg,
using desktop GL 3.3 core (same dialect as macOS).

**Files**: `src/gfx/GlHeaders.h`, `src/gfx/SdlGlContext.cpp`, `CMakeLists.txt`,
`src/ui/TextRenderer.cpp`, `src/ui/Config.cpp`, `third_party/glad/` (new),
`README.md` (Windows build section), `THIRD_PARTY_NOTICES.md` (glad).

**Steps**:
1. **GL loader**: unlike macOS (framework exports) and GLES2 (libGLESv2 exports),
   Windows only exports GL 1.1 — every modern entry point must be loaded at runtime.
   Vendor glad2 into `third_party/glad/` (files: `include/glad/gl.h`,
   `include/KHR/khrplatform.h`, `src/gl.c`), generated for **API gl:core=3.3, C**.
   Generate with `pip install glad2 && python -m glad --api='gl:core=3.3' --out-path=third_party/glad c`
   (or the web service https://gen.glad.sh with the same settings). Record version
   + license (MIT/Apache) in THIRD_PARTY_NOTICES.md.
2. `GlHeaders.h`:
   ```c++
   #if defined(__APPLE__)
   #include <OpenGL/gl3.h>
   #define GEISS4PI_GL_CORE 1
   #elif defined(_WIN32)
   #include <glad/gl.h>
   #define GEISS4PI_GL_CORE 1
   #else
   ... (GLES2 branch unchanged)
   ```
3. `SdlGlContext.cpp`: the core-profile attribute block currently guards on
   `__APPLE__` — change to `#if defined(__APPLE__) || defined(_WIN32)`. After
   `SDL_GL_CreateContext` succeeds, on `_WIN32` only:
   `if (!gladLoadGL((GLADloadfunc)SDL_GL_GetProcAddress)) { fprintf(stderr, "gladLoadGL failed\n"); return false; }`
4. `CMakeLists.txt`: pkg-config doesn't exist on MSVC. Restructure dependency
   lookup:
   ```cmake
   if(WIN32)
     find_package(SDL2 CONFIG REQUIRED)
     find_package(SDL2_ttf CONFIG REQUIRED)
     find_package(CURL REQUIRED)
     target_sources(geiss4pi PRIVATE third_party/glad/src/gl.c)
     target_include_directories(geiss4pi PRIVATE third_party/glad/include)
     target_link_libraries(geiss4pi PRIVATE SDL2::SDL2 SDL2::SDL2main
       $<IF:$<TARGET_EXISTS:SDL2_ttf::SDL2_ttf>,SDL2_ttf::SDL2_ttf,SDL2_ttf::SDL2_ttf-static>
       CURL::libcurl)
   else()
     ... (existing pkg-config path unchanged)
   endif()
   ```
   Also `target_compile_definitions(geiss4pi PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)`
   on WIN32 (the code uses `std::getenv`, `std::min/max`).
   Build docs for README: `vcpkg install sdl2 sdl2-ttf curl:x64-windows`, configure
   with `-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake`.
5. `TextRenderer.cpp` font candidates: append
   `"C:\\Windows\\Fonts\\consola.ttf"` and `"C:\\Windows\\Fonts\\cour.ttf"`.
6. `Config::defaultPath()` (`Config.cpp:14`): on `_WIN32` use
   `%APPDATA%\geiss4pi\config.json` (`std::getenv("APPDATA")`), keeping the
   existing Linux/macOS logic under `#else`.
7. `main()` on Windows with SDL2main: keep the signature
   `int main(int argc, char** argv)` (SDL2main requires exactly this — it already is).

**Acceptance**: macOS/Linux build still compiles and runs (this is mandatory even
without Windows hardware). On Windows: `cmake --build build --config Release`
succeeds; `geiss4pi.exe --audio synth` opens and animates; HUD text renders.

## B2 — Windows system-audio capture (WASAPI loopback via miniaudio)

**Goal**: `geiss4pi.exe` reacts to whatever Windows is playing, with zero setup.
WASAPI loopback is a public API (Vista+) that captures the default *playback*
device; miniaudio wraps it in a few lines.

**Files**: `third_party/miniaudio/miniaudio.h` (new, vendored),
`src/audio/miniaudio_impl.cpp` (new), `src/audio/LoopbackSource.h`/`.cpp` (new),
`src/main.cpp`, `CMakeLists.txt`, `THIRD_PARTY_NOTICES.md`, `README.md`.

**Steps**:
1. Vendor the latest single-header miniaudio (`miniaudio.h`, MIT-0/public-domain
   dual license — note it in THIRD_PARTY_NOTICES.md, from
   github.com/mackron/miniaudio).
2. `src/audio/miniaudio_impl.cpp`: exactly
   ```c++
   #define MINIAUDIO_IMPLEMENTATION
   #define MA_NO_ENCODING
   #define MA_NO_DECODING
   #include <miniaudio/miniaudio.h>
   ```
   compiled only on WIN32 (CMake `if(WIN32) target_sources(... )`).
3. `LoopbackSource` implements `AudioSource` (`src/audio/AudioSource.h`: push mono
   float PCM at 44.1 kHz into the `RingBuffer`):
   - `start()`: `ma_device_config cfg = ma_device_config_init(ma_device_type_loopback);`
     `cfg.capture.format = ma_format_f32; cfg.capture.channels = 2;`
     `cfg.sampleRate = 44100; cfg.dataCallback = &LoopbackSource::onData;`
     `cfg.pUserData = this;` then `ma_device_init(nullptr, &cfg, &device_)` +
     `ma_device_start`. Return false (with stderr detail) on any MA error.
   - `onData` (static): input is interleaved stereo f32; downmix
     `mono = (L + R) * 0.5f` into a small stack buffer (frameCount ≤ 4096 per
     callback; loop in chunks if larger) and `ring->push(...)` following the
     pattern of the existing sources (`SdlCaptureSource.cpp` shows the exact
     RingBuffer usage — mirror it).
   - `name()`: `"wasapi-loopback"`.
4. `main.cpp`: accept `--audio loopback`; make it the DEFAULT on `_WIN32` (the
   audioMode default ladder at `main.cpp:78` gains a `#elif defined(_WIN32)`
   branch). If `start()` fails, print a warning and fall back to
   `SyntheticSource` instead of exiting (change the current hard-exit at
   `main.cpp:163` into: try selected source → on failure, warn and construct
   SyntheticSource; keep the hard exit only if the synth itself fails).
5. The fallback behavior in step 4 applies to all platforms and also prepares B3.

**Acceptance**: on Windows, play music in any app, run `geiss4pi.exe` — console
prints `Audio source: wasapi-loopback` and visuals follow the music; pausing the
music calms the visuals within ~2 s (and, post-A2, the screen fades to black). On
macOS/Linux the build is unaffected. If no Windows hardware: code compiles in the
non-WIN32 build (i.e., properly fenced) and the task is marked "pending hardware".

## B3 — macOS system-audio capture (Core Audio process tap)

**Goal**: same zero-setup capture on macOS. Use the modern Core Audio *process tap*
API (macOS 14.2+, the mechanism apps like Audio Hijack use): a global tap on all
processes' audio, wrapped in a private aggregate device we read from. This is the
hardest task in the plan — APIs are verified against Apple's headers
(`CoreAudio/AudioHardwareTapping.h`, `CATapDescription.h`); if a signature differs
at compile time, trust the SDK header and adapt, keeping the flow below.

**Files**: `src/audio/MacSystemAudioSource.h` (new),
`src/audio/MacSystemAudioSource.mm` (new, Objective-C++), `src/main.cpp`,
`CMakeLists.txt`, `README.md` (macOS permissions section).

**Steps**:
1. CMake (APPLE only): add the `.mm` file, and
   `target_link_libraries(geiss4pi PRIVATE "-framework CoreAudio" "-framework AudioToolbox" "-framework Foundation")`.
   `.mm` compiles as Objective-C++ automatically by extension.
2. `MacSystemAudioSource : AudioSource`, all Core Audio work inside the `.mm`:
   - Gate everything with `if (@available(macOS 14.2, *))`; otherwise `start()`
     returns false after printing: install BlackHole (github.com/ExistentialAudio/BlackHole),
     set it as output (or a Multi-Output Device), and run with `--audio capture`.
   - `start()` flow:
     a. `CATapDescription* desc = [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses:@[]];`
        (global system mix, excluding nothing); set `desc.name = @"geiss4pi tap"`,
        `desc.privateTap = YES`, `desc.muteBehavior = CATapUnmuted;`
     b. `AudioObjectID tap = kAudioObjectUnknown; AudioHardwareCreateProcessTap(desc, &tap);`
        — check OSStatus.
     c. Create a private aggregate device whose tap list contains the tap:
        dictionary keys `kAudioAggregateDeviceUIDKey` (any unique string),
        `kAudioAggregateDeviceNameKey`, `kAudioAggregateDeviceIsPrivateKey: @YES`,
        `kAudioAggregateDeviceTapListKey: @[ @{ kAudioSubTapUIDKey: desc.UUID.UUIDString } ]`,
        `kAudioAggregateDeviceTapAutoStartKey: @YES`. Call
        `AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)dict, &aggregateID)`.
     d. Read the tap's stream format via `kAudioTapPropertyFormat` on the tap
        object (`AudioObjectGetPropertyData`) to learn sample rate/channels —
        do NOT assume 44.1 kHz: if the device runs at 48 kHz, either configure the
        analyzer accordingly or do a cheap linear resample to 44.1 kHz in the
        callback (the Analyzer assumes 44.1 kHz; resample — a simple
        position-accumulator linear interpolator is sufficient for visualization).
     e. `AudioDeviceCreateIOProcIDWithBlock(&ioProcID, aggregateID, NULL, ^(...))`;
        in the block, the tap audio arrives in `inInputData`; downmix all channels
        to mono float, resample if needed, push to the RingBuffer. Then
        `AudioDeviceStart(aggregateID, ioProcID)`.
   - `stop()`: `AudioDeviceStop`, `AudioDeviceDestroyIOProcID`,
     `AudioHardwareDestroyAggregateDevice`, `AudioHardwareDestroyProcessTap` — in
     that order, each guarded.
   - `name()`: `"coreaudio-system-tap"`.
3. Permissions: first use triggers the "System Audio Recording" TCC prompt,
   attributed to the terminal app during development. Document in README: if
   capture starts but delivers silence, check System Settings → Privacy & Security
   → Screen & System Audio Recording. (The final .app bundle needs
   `NSAudioCaptureUsageDescription` in Info.plist — that lands in B5.)
4. `main.cpp`: `--audio system`, default on `__APPLE__` (same default-ladder edit
   as B2; the B2 fallback-to-synth logic covers start() failure).

**Acceptance**: on macOS 14.2+, play music in Music/Spotify, run
`./build/geiss4pi` (no flags) — console prints `Audio source: coreaudio-system-tap`,
the TCC prompt appears once, and after approval the visuals follow the music.
On macOS < 14.2 the BlackHole guidance prints and the app falls back to synth
instead of crashing.

## B4 — Multi-display fullscreen (projector mode)

**Goal**: put the visualization fullscreen on any connected display (projector) and
toggle it live. Works on all platforms including the desktop dev build.

**Files**: `src/gfx/SdlGlContext.h`/`.cpp`, `src/control/Control.cpp` (key),
`src/main.cpp` (flag + menu items), `src/ui/Config.*` (persist), README.md,
`docs/controls.md`.

**Steps**:
1. `SdlGlContext`: add
   `void setFullscreen(bool on, int displayIndex);` — when `on`: if the window is
   not on `displayIndex`, first `SDL_SetWindowPosition(window_, SDL_WINDOWPOS_CENTERED_DISPLAY(displayIndex), SDL_WINDOWPOS_CENTERED_DISPLAY(displayIndex))`,
   then `SDL_SetWindowFullscreen(window_, SDL_WINDOW_FULLSCREEN_DESKTOP)`; when
   `off`: `SDL_SetWindowFullscreen(window_, 0)`. Also add
   `int displayCount() const { return SDL_GetNumVideoDisplays(); }`.
   Clamp `displayIndex` to the valid range.
2. CLI: `--display N` (default 0) and `--fullscreen` in `main.cpp`; apply right
   after `glContext.init`. Persist both in `Config` (`displayIndex`, `fullscreen`)
   following the existing JSON load/save pattern; CLI flags override config for
   that run and are saved back.
3. Hotkey `F11` toggles fullscreen on the configured display (NOTE: plain `F` is
   already the flash key — do not reuse it). Wire it wherever the other keys live
   (`src/control/Control.cpp`; follow the existing SDL keycode switch).
4. Settings menu (`main.cpp` `menuItems` block, ~line 231): add
   - `Display` with options `"0"`, `"1"`, ... (one per `displayCount()`, built at
     startup) — onChange stores config + if currently fullscreen, re-applies
     fullscreen on the new display;
   - `Fullscreen` with `Off`/`On` — onChange applies + saves.
5. The render path already tracks size per-frame (`swap()` updates
   `width_/height_`, `renderer.resize` is called every frame) — verify present
   viewport is correct after each toggle; A3's integer-scale log will flip
   accordingly, which is expected.

**Acceptance**: with two displays, `./build/geiss4pi --display 1 --fullscreen`
opens fullscreen on the second display; `F11` drops back to a window on that
display and toggles back; `Esc` menu shows Display/Fullscreen entries and they
work; settings survive a restart (check config.json).

## B5 — Bundled assets & packaging

**Goal**: double-clickable artifacts: `geiss4pi.app` (macOS) and a zip with
`geiss4pi.exe` (Windows), each self-contained (presets + font), no system-font or
CWD-relative dependence.

**Files**: `CMakeLists.txt`, `src/main.cpp` (`loadPresets`),
`src/ui/TextRenderer.cpp`, new `assets/fonts/DejaVuSansMono.ttf` (+ its license
file), new `packaging/Info.plist.in`, README.md.

**Steps**:
1. **Exe-relative resource lookup**: add a helper (e.g. `src/ui/Paths.h`, header-only)
   `std::string resourceDir()` returning `SDL_GetBasePath()` (free the returned
   char* per SDL docs). In an .app bundle SDL_GetBasePath points at
   `Contents/Resources/`; for a plain binary, at the executable's directory.
   - `loadPresets` (`main.cpp:37`): prepend `resourceDir() + "presets"` to the
     candidate list (keep the existing relative candidates for dev builds).
   - `TextRenderer::init`: prepend `resourceDir() + "assets/fonts/DejaVuSansMono.ttf"`
     to the font candidate list.
2. Vendor `assets/fonts/DejaVuSansMono.ttf` (DejaVu license is free; include
   `assets/fonts/LICENSE-DejaVu.txt`; note it in THIRD_PARTY_NOTICES.md).
3. **macOS bundle** (CMake option `GEISS4PI_BUNDLE=ON`, default OFF so dev builds
   stay plain): `set_target_properties(geiss4pi PROPERTIES MACOSX_BUNDLE ON
   MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/packaging/Info.plist.in)`.
   Info.plist.in must include `NSAudioCaptureUsageDescription` ("geiss4pi
   visualizes the audio your Mac is playing.") and `NSHighResolutionCapable`.
   Copy `presets/` and `assets/` into `Contents/Resources` via
   `add_custom_command(TARGET geiss4pi POST_BUILD ...)` guarded by the option.
   Ad-hoc sign: `codesign --force --deep -s - geiss4pi.app` (document; real
   signing/notarization is out of scope).
4. **Windows zip**: an `install()` + CPack ZIP setup that lands `geiss4pi.exe`,
   vcpkg runtime DLLs (with MSVC + vcpkg, `$<TARGET_RUNTIME_DLLS:geiss4pi>` +
   `install(FILES ...)`, or rely on vcpkg's applocal deployment and glob the DLLs
   next to the exe), `presets/`, `assets/`.
5. Verify the dev workflow is untouched: plain `cmake -B build` + `./build/geiss4pi`
   from the repo root still finds presets via the relative candidates.

**Acceptance**: macOS: `cmake -B build-bundle -DGEISS4PI_BUNDLE=ON`, build, copy
`geiss4pi.app` to `/tmp`, double-click: it launches, presets load (9 presets in
console), HUD text renders, `--audio system` permission text is the bundle's own.
Windows: unzip on a clean directory, run exe: same checks (pending hardware if none).

## B6 — (LATER, do not start without explicit approval) Classic Geiss effect

Port the original renderer's precomputed warp-map technique as a faithful `classic`
effect: generate Geiss-style warp offset maps on the CPU (from the BSD-3 sources'
`Proc_map.cpp` logic), upload as a small RG offset texture regenerated in scrolling
chunks, and sample it in a GLES2-compatible fragment shader instead of the
closed-form polar warp. This benefits both lines (same engine). Requires reading
the geissomatik/geiss sources first and a design note in docs/ before any code.

---

# Suggested execution order & session boundaries

| Session | Tasks | Machine |
| --- | --- | --- |
| 1 | A1, A2 | macOS (this repo) |
| 2 | A3, A4 | macOS |
| 3 | A5 | macOS |
| 4 | A6 | Real Pi 3B+ (manual, Alberto) |
| 5 | B1, B2 | Windows (or fenced-code-only + macOS build check) |
| 6 | B3 | macOS 14.2+ |
| 7 | B4, B5 | macOS (+ Windows for B5 zip) |

Line A and Line B are independent; A1–A5 first is recommended because A2/A3 fixes
(decay, sharp present) are in the shared engine and improve the desktop app too.
