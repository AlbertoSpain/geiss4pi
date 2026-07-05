# AI Artistic Director

The director decides *what the visuals should do next*; the engine decides *how to draw
them*. All director levels — from a rule table to a remote LLM — communicate through the
same narrow interface: **scene directives**. The director never draws pixels and can be
disabled entirely (pure manual mode) without any visual degradation.

## Inputs: `MusicalState`

Produced by the analysis module every frame (fast features) and every few seconds
(aggregates):

```
fast (per frame):    bass, mid, treble, energy (0..1 smoothed), beat (bool), bpm
aggregates (~5 s):   avg/var of energy per band, beat regularity, dynamics,
                     section-change score (spectral novelty)
L2 additions:        genre label + confidence, mood label + confidence
```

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

- **Beat sync**: preset transitions land on detected beats, never mid-phrase.
- **Section changes**: a spectral-novelty detector (mean absolute difference between the
  current 32-bin spectrum and a slow-moving baseline, vs. an adaptive threshold --
  the same shape as beat detection) triggers a preset switch on the next beat, optionally
  biased toward a preset matching the current L2 mood label.
- **Energy mapping**: `density` (docs/presets.md#density) is continuously set to
  `0.25 + energy * 0.6`, composing with any manual `[`/`]` offset.
- **Anti-monotony**: if nothing changed for 60 s, schedule a soft transition on the next beat.

L1 rules are a small table over `MusicalState` thresholds — deterministic and testable
with fixture WAVs (not yet automated -- see docs/roadmap.md).

## Level 2 — Local classifier (heuristic today, TFLite later)

`src/director/MoodClassifier.h` defines the integration seam: `classify(MusicalState) ->
{mood, confidence}`. **What ships today is `HeuristicMoodClassifier`** -- a small rule
table over a slow feature aggregate (energy, bpm, bass/treble balance), *not* a trained
model. It runs every 5 s on the main thread (cheap enough not to need a worker thread
yet) and biases which preset L1 picks on a section change:

- mood *energetic* (high energy + bpm) → prefer `Vortex`/`Photon Storm`/`Strobe`;
- mood *calm* (low energy) → prefer `Liquid`/`Plasma Dream`;
- mood *dark* (bass-heavy) → prefer `Tunnel`/`Warp Core`;
- mood *bright* (treble-heavy) → prefer `Nebula`/`Analyzer`.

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
