# AI Artistic Director

The director decides *what the visuals should do next*; the engine decides *how to draw
them*. All director levels — from a rule table to a remote LLM — communicate through the
same narrow interface: **scene directives**. The director never draws pixels and can be
disabled entirely (pure manual mode) without any visual degradation.

## Inputs: `MusicalState`

Published by the analysis module every ~12 ms:

```
levels:     bass, mid, treble, energy (0..1), drive (slow loudness vs. this song)
rhythm:     bpm, beat grid position (beatInBar 0..3), beatStrength, locked
structure:  breakdown (bool), tension (0..1, build-up)
events:     beatCount, barCount, hitCount, dropCount, sectionCount
```

Events are counters, not flags: a state lives ~12 ms and a frame on the Pi 33 ms, so
flags used to be missed (about one beat in three). `EventLatch` turns the counters into
per-frame `beat` / `bar` / `drop` / `section` booleans on the reading side.

### How it hears music (`src/analysis/MusicTracker.cpp`)

- **Tempo**: autocorrelation of the onset envelope (log-spectral flux) over ~12 s,
  requiring support at 1, 2 and 4 beats. When it's steady the tracker is `locked` and
  beats come from a predicted grid, so they keep ticking through fills and breaks;
  otherwise (rubato, ambient) clear single onsets count as beats.
- **Phase and downbeat**: the kick decides which pulse is the beat, the attack before it
  decides exactly when; the bar starts where bass hits and chord changes pile up (4/4
  assumed). A drop re-anchors the bar.
- **Hits**: attacks clearly harder than what the song has got us used to. A steady kick
  never qualifies, however loud; accents, fills and drops do. Beats only pulse the picture
  gently, hits make it jump.
- **Breakdown / drop**: bass well below what this song has been doing for over a second is
  a breakdown; a real bass hit after at least 3 s of it is the drop. Rising highs in
  between are `tension`.
- **Section change**: the last half second no longer sounds like the six before it,
  relative to how much the music normally moves.

## Output: scene directives

A directive is plain data — target values and envelopes, no code:

```jsonc
{
  "at": "next_beat",            // "now" | "next_beat" | "next_section" | {"in_s": 20}
  "preset": "tunnel",           // optional: switch preset (interpolated)
  "params": {                   // optional: parameter envelopes on the offset layer
    "feedback":   { "to": 0.985, "over_s": 20 },
    "warp.zoom":  { "to": -0.004, "over_s": 5 }
  },
  "reason": "chorus building"   // for logs/HUD only
}
```

Directives are queued (MPSC) and drained once per frame by the scene module. Manual
keyboard input overrides directives per-parameter with a grace period (see
[controls.md](controls.md)).

## Level 1 — Rule engine (in-process, always available)

Latency: milliseconds. No network, no models. Implemented in `src/director/Director.cpp`.

| The music does | The director does |
| --- | --- |
| Drop | hard cut (0.12 s) on the spot to a wild scene, with a flash, burst and picture punch |
| Bass drops out | melts over a bar into a calm scene, so the drop has something to contrast with |
| Build-up | speeds the motion up with `tension` |
| New section | changes on the beat or the next downbeat |
| Every 4 bars | small shift along the palette |
| 8 bars of the same (16 if quiet) | moves on, on the downbeat |

- **One journey**: scenes share the black background and the same starfield, and keep the
  current colors when they change. Only a drop or a new section brings a new palette.
- **Scene choice**: presets carry an `intensity` (docs/presets.md); the pick is random but
  weighted towards the ones that suit the moment, and never one of the last three.
- **Scene Change** menu setting: *Music* follows the table; *Max 10-60 s* replaces only
  the last row with a time limit (still landing on a downbeat).
- **Density** (docs/presets.md#density) follows `drive` slowly, composing with any manual
  `[`/`]` offset.
- **Manual choice wins**: a preset picked by hand is left alone for 15 s.

Every decision is logged (`journalctl -u geiss4pi | grep director`), and the `Tab` HUD
shows the beat, drive and structure it is hearing. `geiss4pi --selftest music` runs the
analyzer and director over a synthetic song with a known structure and checks they follow
it; `--audio synth` plays that song.

## Level 2 — Local classifier (heuristic today, TFLite later)

`src/director/MoodClassifier.h` defines the integration seam: `classify(MusicalState) ->
{mood, confidence}`. **What ships today is `HeuristicMoodClassifier`** -- a small rule
table over a slow feature aggregate (energy, bpm, bass/treble balance), *not* a trained
model. It runs every 5 s on the main thread (cheap enough not to need a worker thread
yet) and biases which preset L1 picks:

mood *energetic* (high energy + bpm) raises the intensity L1 asks for, mood *calm* (low
energy) lowers it; *dark* and *bright* are reported but don't bias anything yet.

Swapping in a genuine TensorFlow Lite/ONNX Runtime classifier later only requires a new
`MoodClassifier` implementation -- no call-site changes. Model choice/training remains
tracked in the roadmap.

## Level 3 — Remote LLM ("artistic director")

Implemented in `src/director/LlmDirector.cpp` (libcurl + nlohmann/json), **opt-in and
disabled by default** (`ui/Config.h`: `llm_enabled`, `llm_endpoint`, `llm_api_key`).
Periodically (default every 20 s, on its own thread), it POSTs a JSON summary to the
configured endpoint and expects a JSON reply naming a preset:

```
→ POST {endpoint}
  { "summary": "bpm=140 energy=0.82 bass=0.71 current_preset=Nebula",
    "presets": ["Nebula", "Tunnel", "Liquid", "Vortex", "Strobe", ...] }
← { "preset": "Vortex", "reason": "ride the build-up" }
```

This is a deliberately simplified first cut of the fuller directive schema sketched
earlier in this document (timing hints like `"at": "next_section"` and parameter
envelopes are not implemented yet -- the directive only ever names a preset, applied
with a fixed 3 s transition). Design constraints, honored today:

- **The LLM is a director, not a renderer**: the response can only ever name one of the
  known preset names; anything else (unknown preset, malformed JSON, empty response) is
  logged and dropped -- L1(+L2) keeps running underneath, unaffected.
- **Graceful degradation**: no endpoint configured, no network, timeout (10 s), or a
  non-2xx response → simply no directive that cycle. L3 failures are invisible to the
  audience by construction.
- **Provider-agnostic**: any HTTP endpoint that accepts this small JSON body and returns
  `{"preset": ..., "reason": ...}` works -- point it at a thin adapter in front of any
  LLM API. An `Authorization: Bearer <api_key>` header is sent when an API key is set.
- **Manual priority preserved**: directives are only applied while auto mode is on
  (`director.enabled()`); manual keyboard control is never overridden by L3.

Full timing/envelope support (`at: next_beat/next_section`, gradual parameter
transitions rather than instant preset swaps) remains future work -- see docs/roadmap.md.

## Composition

The three levels stack, they do not replace each other:

```
L1 rules ──────────────► directives (fast, always on when auto mode enabled)
L2 labels ─► bias L1 ──► better preset/palette choices
L3 LLM ────────────────► sparse, high-level directives that override L1 targets
manual input ──────────► overrides everything (grace period, then resume)
```

Priority: manual > L3 > L1(+L2 bias). All arbitration happens in the scene module's
offset layer — a single, testable place.
