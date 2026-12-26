# Presets

A preset is a JSON file describing a complete visual scene. Presets live in `presets/`
(built-in) and `/var/lib/geiss4pi/presets/` (user) on the appliance. They are hot-loaded
and switching between presets interpolates every numeric parameter over a configurable
transition time.

## Schema (v6)

```jsonc
{
  "schema": 1,
  "name": "Nebula",                 // display name
  "author": "geiss4pi",             // optional

  "effect": "warp_feedback",        // which shader family renders this preset:
                                     // "warp_feedback" | "particles" | "plasma" |
                                     // "tunnel" | "spectrum" (docs/architecture.md#gfx)

  "intensity": 0.5,                 // v6: 0 (calm) .. 1 (wild); the director matches it to
                                     // the music
  "ambient": 0.2,                   // v6: brightness of the drifting palette-colored glow
                                     // behind everything (0 = black background)

  "density": 0.5,                   // 0..1: how much is on screen (effect-specific --
                                     // particle count, spectrum bars, band frequency...).
                                     // Also the shared lever for the director and the
                                     // auto perf-fallback (see #density below).

  "mirror": "off",                  // "off" | "horizontal" | "kaleidoscope" -- a
                                     // post-transform that composes with any effect

  "warp": {
    "zoom": 0.995,                  // radial scale per frame: <1 expands outward, >1 sucks inward
    "rotate": 0.003,                // radians per frame
    "swirl": 0.25,                  // extra rotation as a function of radius (-1..1)
    "wobble": 0.15,                 // sinusoidal UV perturbation amplitude (0..1)
    "wobble_speed": 0.7             // wobble oscillation speed (Hz-ish)
  },

  "feedback": 0.97,                 // previous-frame decay multiplier (0..1)

  "waveform": {
    "mode": "line",                 // "line" | "circle" | "dots" | "none"
    "amplitude": 0.35,              // vertical scale, fraction of screen height
    "thickness": 2.0,               // line width in pixels (clamped by GL limits)
    "brightness": 1.0,              // seed intensity multiplier
    "scale": 1.0                    // geometry scale toward screen center; < 1 is the
                                     // original-Geiss wave tunnel: new waves spawn small
                                     // and the feedback zoom (< 1) runs the old ones
                                     // outward toward the viewer
  },

  "palette": {
    "name": "fire",                 // "fire" | "ocean" | "aurora" | "mono" | "rainbow"
    "cycle_speed": 0.05             // hue-cycling speed (0 = static)
  },

  "beat": {
    "flash": 0.25,                  // additive white flash on beat (0..1)
    "zoom_kick": 0.012,             // extra outward zoom impulse on beat
    "rotate_kick": 0.0,             // rotation impulse on beat (radians)
    "decay": 6.0                    // impulse decay rate (1/s)
  },

  "audio_mod": {
    "bass_to_zoom": 0.5,            // how much bass speeds up the zoom drift (0..1)
    "treble_to_brightness": 0.3     // treble modulates seed brightness (0..1)
  },

  "overlays": {                     // v3: composited overlay effects (see #overlays below)
    "burst":   {
      "enabled": false,             // radial dot burst on every strong beat
      "count": 32,                  // particles per burst
      "speed": 0.55                 // outward speed, clip-units/s
    },
    "chasers": {
      "enabled": false,             // ring of dots orbiting the screen center
      "count": 8,                   // dots in the ring
      "radius": 0.30                // orbit radius, fraction of half-height
    },
    "comets": {                     // v5: bright heads cruising across the screen
      "enabled": false,
      "count": 3,                   // comets in flight at once
      "speed": 0.25                 // cruise speed, clip-units/s
    },
    "grid": {                       // v5: dot lattice stamped once per interval,
      "enabled": false,             // then dissolved into smoke by the warp
      "size": 24,                   // size x size dots
      "interval_s": 6.0             // seconds between stamps
    },
    "starfield": {                  // v5: perspective fly-through ("journey")
      "enabled": false,
      "count": 90,                  // stars in flight
      "speed": 0.5                  // fly-through speed (depth units/s)
    }
  },

  "per_frame": {                    // v4: MilkDrop-style per-frame equations (see #per-frame)
    "zoom": "base + 0.004 * sin(time * 0.07)",
    "swirl": "base * (0.75 + 0.35 * sin(time * 0.11))"
  },

  "per_vertex": {                   // v4c: warp-mesh displacement field (see #per-vertex)
    "dx": "0.008 * sin(rad * 9 - time * 0.5) * cos(ang)",
    "dy": "0.008 * sin(rad * 9 - time * 0.5) * sin(ang)"
  },

  "transition_s": 2.0               // default interpolation time when switching TO this preset
}
```

All keys are optional; missing values fall back to engine defaults (which equal the
values shown for `Nebula` above, except modulations which default to 0).

## Semantics

- **effect** selects the fragment-shader technique. All five share one uniform interface
  (`docs/architecture.md#gfx`) so switching between them never changes the pipeline
  shape -- only which program runs the "effect pass" for that frame.
- **density** is effect-specific: `particles` maps it to particle cell size/count,
  `plasma`/`tunnel` map it to spatial frequency ("busyness"), `spectrum` maps it to bar
  length range, and `warp_feedback` uses it as a secondary wobble-harmonic amount. It is
  set by the active preset, nudged live with `[`/`]`, and continuously modulated by the
  director from music energy -- manual input, director, and (future) perf-fallback all
  share this one normalized 0..1 knob.
- **mirror**: `horizontal` folds the UV across the vertical axis; `kaleidoscope` folds
  it into an 8-way radial symmetry. Applied before the effect samples/computes anything,
  so it composes with every effect type.
- **warp.zoom** is the heart of the Geiss look. Since A7.6 *every* effect resamples its
  trail through the shared "journey" transform: previous frames are re-read rotated by
  `rotate` and scaled by `zoom` around a slowly wandering center, with a smoke-like
  turbulence proportional to `wobble` and the treble band. Values slightly below 1.0 make
  drawn material expand outward and dissolve; slightly above 1.0 create tunnels that
  swallow the waveform. Combined with `rotate` and `swirl` this produces spirals and
  vortices. (`warp_feedback` layers its extra swirl/wobble field on the same center, so
  switching effects never jumps.)
- **feedback** controls trail persistence. 0.90 = short ghosting; 0.99 = long trails
  (beware of saturation — the engine clamps accumulated brightness).
- **waveform.amplitude** is additionally scaled by the music globally (quiet ~0.6x,
  loud ~1.6x, extra push on beats) so waves visibly swell with the track. A preset that
  wants a different response can override it with a per-frame `wave_amplitude` equation.
- **beat.\*** parameters are *impulses*: applied on beat detection, decayed exponentially
  by `decay`. This is what makes visuals "hit" with the music.
- **Zoom drift**: `warp.zoom` below 1 carries the trails outward and fills the screen,
  above 1 it sucks them into the center. `zoom_kick` pushes outward and `bass_to_zoom`
  accelerates whatever direction the preset has. The whole flow surges on hits.
- **ambient** is a few faint nebula patches with black between them, computed per warp-mesh
  vertex, so it is nearly free on the Pi. Keep it low (built-ins use 0.05-0.16).
- **Black stays black**: bright areas of the trails burn off faster than dim ones, so no
  `feedback` value can build up into a white screen.
- **audio_mod.\*** are continuous modulations from the smoothed `MusicalState` features.

## Overlays

Overlays (schema v3) are small composited effects drawn additively into the feedback
FBO right after the waveform seed pass — the warp then smears them into trails for
free, which is what makes the original Geiss read as "rich" at negligible cost.

- **burst**: on every strong beat (rate-limited to one per 0.15 s), `count` dots
  explode radially from the screen center at `speed` (scaled up to 1.4x by beat
  strength), evenly spaced with a random per-burst rotation, colored along the active
  palette. Particles live 1.2 s; their trails fade via the preset's `feedback`.
- **chasers**: `count` dots orbit the center at `radius` (breathing up to +35% with
  the mids), completing half a revolution per beat at the detected BPM.
- **comets** (v5): `count` bright heads cruising across the screen on gently curving
  paths (speed breathes with `energy`); the warp draws their tails. When one leaves
  the screen a new one enters from a random edge — discrete *events*, the original
  Geiss's "missiles".
- **grid** (v5): a `size`×`size` lattice of dim dots stamped into the feedback buffer
  for a single frame every `interval_s`; from then on it only exists as trails, which
  the warp's turbulence pulls apart like smoke — the original's dissolving dot grids.
- **starfield** (v5): a perspective fly-through. Stars advance toward the viewer
  (speed scales with `energy` and kicks on beats), are drawn in three depth bands
  (nearer = bigger and brighter) with short interpolated streaks, and respawn deep
  when they fly past — the "journey" look, especially over an outward warp
  (`zoom` < 1) that stretches the streaks.

During preset transitions, `speed`/`radius` interpolate; `enabled`/`count` switch to
the target preset's values immediately.

## Per-frame equations

Schema v4 borrows MilkDrop's core trick: presets stop being static numbers and become
*programs*. Each key under `"per_frame"` holds an expression string that is re-evaluated
every frame and **replaces** the static value of the parameter with the same name. The
variable `base` is that static value, so `"base + ..."` modulates instead of replacing.

Equatable parameters: `zoom`, `rotate`, `swirl`, `wobble` (from `warp`), `feedback`,
`density`, `wave_amplitude`, `wave_brightness` (from `waveform`), `cycle_speed`
(from `palette`), and the beat responses `flash`, `zoom_kick`, `rotate_kick` (from
`beat`; the equation computes the impulse *strength* — it is still multiplied by the
decaying beat impulse afterwards, so e.g. `"flash": "base * (1.4 - 0.8 * energy)"`
flashes harder when the track is quiet).

Available variables:

| Variable | Meaning |
| --- | --- |
| `time` | seconds since engine start, scaled by Motion Speed (config `motion_speed`) |
| `dt` | frame delta in seconds |
| `bass`, `mid`, `treb` | smoothed band levels from the analyzer, ~0..1 (`treble` is an alias for `treb`) |
| `energy` | overall smoothed loudness, ~0..1 |
| `beat` | beat impulse: 1 on beat detection, exponential decay after (`beat.decay`) |
| `bpm` | detected tempo |
| `base` | the preset's static value for this parameter |

Grammar: `+ - * / %`, unary minus, parentheses; functions `sin cos tan abs sqrt exp log
floor fract sign` (1 arg), `pow min max atan2` (2), `clamp(x, lo, hi)` `lerp(a, b, t)` (3);
constants `pi`, `tau`. Expressions compile once at preset load (a syntax error prints a
warning and that equation is ignored); evaluation is a fixed-stack interpreter with no
per-frame allocations, and guarded math (`1/0` → 0, non-finite results fall back to
`base`) so a bad equation can never inject NaNs into the feedback loop.

During preset transitions each side's equations run against its own `base` and the two
*results* interpolate, so crossfades stay continuous even when only one side has an
equation. Tuning taste: this appliance aims for slow and hypnotic — prefer long periods
(`sin(time * 0.05)` ≈ 2 min) and small amplitudes over frantic modulation.

## Per-vertex warp equations

MilkDrop's second pillar (schema v4c): instead of one warp formula applied uniformly,
`"per_vertex"` defines a *displacement field*. The engine evaluates `dx`/`dy` on a
coarse mesh (24×18 cells) every frame, the GPU interpolates across each cell for
free, and the result is added to the feedback sample position — on top of the normal
zoom/rotate/swirl warp. This enables warp *shapes* impossible with the uniform
parameters: ripples radiating from the center, directional flows, radial pinches.

`dx`/`dy` are in UV units (1.0 = full screen width/height — keep them small, ~0.01).
All per-frame variables are available plus four per-vertex ones:

| Variable | Meaning |
| --- | --- |
| `x`, `y` | vertex position, 0..1 across the screen |
| `rad` | distance from the screen center: 0 at the center, 1 at the corners |
| `ang` | angle around the center, -pi..pi |

`base` is 0 here (there is no static value to modulate). Only the `warp_feedback`
effect consumes the field; other effects ignore it. During transitions both presets'
fields are evaluated and blended. Cost: ~475 expression evaluations per frame on the
CPU — negligible even on the Pi — and the mesh rasterizes for the same GPU price as
the fullscreen quad. Example (a bass-coupled ripple radiating from the center, from
`03_liquid.json`):

```jsonc
"per_vertex": {
  "dx": "0.008 * sin(rad * 9 - time * 0.5) * cos(ang) * (0.6 + 0.8 * bass)",
  "dy": "0.008 * sin(rad * 9 - time * 0.5) * sin(ang) * (0.6 + 0.8 * bass)"
}
```

## Live overrides

Keyboard actions ([controls.md](controls.md)) apply *offsets* on top of the active preset
(e.g. arrow keys bias zoom/rotation). Offsets persist across preset switches and reset
with `R`. The director (auto mode) manipulates the same offset layer, so manual and
automatic control compose predictably — and a keypress always beats the machine.

## Built-in presets (initial set)

Preset files are numbered (`presets/01_nebula.json` ... `presets/12_aurora.json`)
because loading order previously depended on filesystem directory-iteration order,
which is undefined and differed between macOS and the real Pi — the numeric prefix
makes the key order deterministic and intentional everywhere. `1`-`9` and `0` select the
first ten; `N`/`P` reach the rest.

Every built-in preset enables the same starfield fly-through: star positions live in the renderer, not the preset, so switching
presets never resets the field — the space journey continues seamlessly across
the whole set.

| Slot | Name | Effect | Intensity | Character |
| --- | --- | --- | --- | --- |
| 1 | Nebula | warp_feedback | 0.35 | slow outward drift, fire palette, dissolving dot grid |
| 2 | Vortex | warp_feedback | 0.75 | strong swirl, rainbow cycling, kaleidoscope |
| 3 | Liquid | warp_feedback | 0.25 | heavy wobble, low rotation, aurora palette |
| 4 | Deep Voyage | warp_feedback | 0.15 | starfield fly-through + comets, ocean palette |
| 5 | Tunnel | warp_feedback | 0.5 | circular wave spinning outward, ocean palette |
| 6 | Warp Core | tunnel | 0.7 | scrolling depth rings, bursts and chasers |
| 7 | Photon Storm | particles | 0.9 | three-depth particle field, rainbow cycling |
| 8 | Hyperspace | tunnel | 0.85 | fire rings with a fast starfield |
| 9 | Mandala | tunnel | 0.45 | kaleidoscopic circular wave over rainbow rings |
| 10 | Event Horizon | warp_feedback | 0.55 | big swelling wave, aurora palette |
| 11 | Solar Flare | spectrum | 0.8 | the spectrum as flares around a dark sun |
| 12 | Aurora | plasma | 0.2 | mirrored curtains of light behind the wave |

`Space` picks a random preset; `E` cycles the effect type live (independent of the
active preset), and `K` cycles the mirror/kaleidoscope modifier.
