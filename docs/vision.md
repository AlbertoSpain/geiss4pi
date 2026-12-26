# Vision

## What we are building

A dedicated **music visualization appliance** for the Raspberry Pi 3B and 3B+: flash an SD card,
plug the Pi into a TV, pair your phone, press play — and the room fills with real-time,
audio-driven visuals in the spirit of the classic Geiss Winamp plugin. A keyboard turns
it into an instrument: presets, zoom, rotation, color and flash respond instantly, making
it usable both as a living-room toy and as a professional VJ tool for venues.

## Why Geiss

Geiss (1998–2009, 4.6M+ downloads, open-sourced in 2022) achieved mesmerizing visuals with
a brutally simple core loop:

1. **Draw** the audio waveform into the frame.
2. **Warp** the frame (zoom/rotate/swirl with bilinear sampling and slight decay).
3. Repeat at high frame rates.

The feedback loop turns simple seeds into organic, flowing, psychedelic motion. On 1998
CPUs this required heroic assembly optimizations and precomputed warp maps; on the Pi's
GPU it is a trivial fragment shader — which frees the budget for analysis and direction.

## Guiding principles

1. **Appliance first.** No desktop, no login, no configuration files to edit. Boot straight
   into visuals. All configuration happens in a simple on-screen menu (like Recalbox or
   Kodi), navigable with the same keyboard used for live control. A first-boot tutorial
   teaches the controls in under a minute.
2. **Deterministic renderer, swappable brain.** The render engine consumes a `SceneState`
   and produces 60 fps, always. Everything that *decides* (rules, classifiers, LLMs)
   lives behind that state and can be replaced or disabled without affecting rendering.
3. **Flexible audio I/O.** The Pi has many possible audio setups; we support them rather
   than forcing one. **Audio output is independently configurable from day one: HDMI
   only, 3.5mm jack only, or both at the same time** — a menu setting, not a rebuild:

   | Setup | Input | Output | Notes |
   | --- | --- | --- | --- |
   | **Recommended** | Bluetooth A2DP | HDMI (audio+video) | Most stable, one cable to TV |
   | Hi-Fi | Bluetooth A2DP | 3.5mm jack | Jack quality is modest (PWM DAC) |
   | **Dual out (default-capable)** | Bluetooth A2DP | HDMI **+** jack simultaneously | Combined PipeWire sink, on by default |
   | Line in | USB audio interface | HDMI / jack / both | For DJs/venues, lowest latency |
   | Loopback | Local player monitor | HDMI / jack / both | Visualize what the Pi itself plays |

   Bluetooth in **and** out simultaneously is discouraged on the 3B+ (single radio:
   latency, dropouts). Keyboards use BT HID/LE — a different profile — so BT audio +
   BT keyboard coexist fine.
4. **Playable.** Latency from audio to pixels must stay low enough that beats feel
   synchronized (< ~100 ms). Keyboard actions must apply on the next frame.
5. **Scale up gracefully.** The same architecture should run richer shaders on a Pi 5 or a
   PC without redesign. Performance targets for the 3B+: 1080p@60 for the core warp loop,
   with automatic fallback to 720p if the frame budget is exceeded.

## Experience pillars

- **"Encender y disfrutar"** — from power-on to visuals in seconds, zero friction.
- **Play mode** — a person with a keyboard improvises visuals over the music (game-like).
- **Auto mode** — the AI director builds a visual narrative unattended (installation/venue).
- **Nostalgia with a twist** — honor the Geiss aesthetic (feedback warps, waveform seeds,
  palette cycling) while adding what 1998 could not: musical understanding and direction.

## Non-goals (for now)

- MilkDrop preset compatibility (projectM already exists).
- Modern heavy shaders (volumetrics, path tracing) — out of reach for VideoCore IV.
- On-device generative AI imagery.
- MIDI controllers, gamepads and phone/OSC remote control — excluded from the initial
  scope, but the control layer is designed so they can be added later.
