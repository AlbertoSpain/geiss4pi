# Live Controls

geiss4pi is meant to be *played*. Every control applies on the next frame. The initial
version supports USB/Bluetooth HID keyboards; the control layer normalizes hardware
events into `ControlEvent`s, so MIDI/gamepad/phone backends can be added later without
touching the rest of the system.

## Keyboard map (visualizer mode)

| Key | Action |
| --- | --- |
| `1` … `9` | Select preset slot (interpolated transition) |
| `0` | Select preset 10 |
| `N` / `P` | Next / previous preset (wraps; reaches presets beyond the digit keys) |
| `Space` | Random preset |
| `↑` / `↓` | Zoom bias out / in |
| `←` / `→` | Rotation bias counter/clockwise |
| `W` / `S` | Trail length up / down (longer trails = fuller, brighter screen) |
| `F` | Flash (manual beat impulse) |
| `C` | Cycle palette |
| `V` | Cycle waveform mode (line / circle / dots / none) |
| `E` | Cycle effect type (warp_feedback / particles / plasma / tunnel / spectrum) |
| `K` | Cycle mirror mode (off / horizontal / kaleidoscope) |
| `[` / `]` | Density down / up (how much is on screen) |
| `A` | Toggle auto director (L1 rules + L2 mood bias + L3 if configured) |
| `R` | Reset live offsets to preset defaults |
| `Tab` | Toggle on-screen HUD (off by default -- see below) |
| `Esc` | Open configuration menu |
| `Shift`+`Q` | Quit (plain `Q` does nothing, so a slip can't end a session). On the appliance, bring it back with `sudo systemctl start geiss4pi` or a reboot |

### Too bright, or it looks odd?

Live changes survive scene changes, so a key pressed by accident stays with you. Press
**`R`** to go back to the presets as designed; the `Tab` HUD says *manual changes on*
while any is active, and a restart clears them too. The keys that add light are `W`
(longer trails), `]` (more on screen) and `V` (the *dots* wave is the heaviest).

For overall light there is **Brightness** in the `Esc` menu (40-100%): it dims the visuals
only, applies live and is remembered.

Holding an arrow key accumulates the bias; `R` clears it. Manual density/palette/effect/
mirror overrides persist until `R` is pressed; the director's own density modulation still
applies underneath (composes additively) unless overridden.

## On-screen HUD

**Off by default.** Normal visualization shows no text at all -- `Tab` toggles a HUD
(preset, effect, bpm, energy, density, auto) for debugging/VJ use; it does not persist
across restarts.

## Menu mode (`Esc`)

Opening the menu suspends live control entirely (like a game's pause menu) until closed;
the same keyboard navigates:

| Key | Action |
| --- | --- |
| `↑` / `↓` | Move selection |
| `←` / `→` | Change value |
| `Enter` / `Space` | Confirm (for action items, e.g. "Show Tutorial") |
| `Esc` | Close menu |

Current menu items: **Audio Output** (HDMI / Jack / Both, Linux only), **Volume**
(20%-100% software volume on the default sink, Linux only; sinks default to 100%
and the phone's own volume stacks on top via AVRCP), **Quality** (Low / Medium /
High internal render resolution, applied live and persisted; the main lever when the
Pi struggles — the upscale is always a soft bilinear blur, never visible pixels),
**Brightness** (40%-100%, visuals only), **Auto Director** (Off / On), **Scene Change** (Music / Max 10-60s: what makes the Auto
Director change scene; *Music* leaves it to drops, sections and phrases, a time adds a
ceiling for stretches where nothing happens), **Motion Speed** (40%-130%; a global pace multiplier over every motion
source -- warp drift, shader animation, overlays, palette cycling -- without changing
any preset's character; defaults to 70% for the original Geiss's slower, trance-like
feel), **Replay Setup Wizard**, **Exit Visualizer** (clean quit; on the appliance
the service does not respawn a menu exit, only crashes), **Shut Down** (Linux only:
powers the whole machine off -- on the appliance it needs the
`image/geiss4pi-sudoers` drop-in installed), **Close**. Audio *source* (synthetic /
capture / PipeWire) is chosen at launch (`--audio`) and isn't hot-swappable yet --
see docs/roadmap.md.

## First-boot setup wizard

A dedicated, **full-screen takeover** shown once on first boot (and replayable from
*Menu → Replay Setup Wizard*) -- modeled after RetroPie/EmulationStation's first-run
configuration UI. It is a genuinely separate screen from the visualizer: while it's
active, the live audio-reactive visualization is **not rendered at all** (no dimmed
backdrop, no blending) -- it's its own background, its own card UI, and only when it
finishes does the process hand off to normal visualization. This was a deliberate fix:
an earlier version drew the wizard as a dimmed overlay on top of the running
visualizer, which contradicted the "no text during normal visualization" rule and
didn't match the intended appliance-boot experience.

Each step mixes **configuration** and **explanation** in one linear flow (unlike a
pure text tutorial): some steps are plain info (any key advances), others are
interactive (`←`/`→` change a setting live, `Enter`/`Space` confirms and advances) --
e.g. the Audio Output and Auto Director steps actually set those options, the same
logic the settings menu itself uses. `Esc` skips the remainder of the wizard at any
time. It won't reappear automatically once completed (tracked in the persisted
config, docs/architecture.md#ui). This is our own in-app wizard, separate from and in
addition to any OS-level first-boot customization (hostname/Wi-Fi/SSH) done via
Raspberry Pi Imager's own dialog when flashing the card -- that's a different tool we
don't control.

The step list is **platform-conditional data**: appliance-only steps simply aren't
added on desktop builds, so the desktop wizard is Welcome → Controls → Auto Director
→ Ready, while the Pi adds Pairing and Audio Output. The wizard stays a pure GL
front-end -- system-level work is delegated to external scripts.

**Pairing step (Pi only)**: a *live* step, not just an explanation. While it is on
screen the appliance is kept Bluetooth-discoverable/pairable, the status line shows
`Visible as "<name>" · waiting for your phone...`, and it flips to a green
`✓ Paired with <device>` the moment a phone connects. The phone shows a 6-digit
confirmation code to its user; the Pi's side is answered by the persistent
auto-confirm agent (image/bt-agent.py), so nothing needs to be typed on the
appliance. All BlueZ interaction lives
in `image/bt-helper.sh` (discoverable-on/off, status), polled every 2 s -- editable
and testable over SSH without recompiling. The status is *verified*, not assumed:
if the adapter is missing, powered off, or refuses discoverable mode (rfkill,
D-Bus permissions), the status line says so (`Bluetooth problem: ...`) instead of
pretending to wait. When the wizard finishes, discoverable mode is switched back
off; already-paired phones reconnect without it.
