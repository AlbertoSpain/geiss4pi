# Live Controls

geiss4pi is meant to be *played*. Every control applies on the next frame. The initial
version supports USB/Bluetooth HID keyboards; the control layer normalizes hardware
events into `ControlEvent`s, so MIDI/gamepad/phone backends can be added later without
touching the rest of the system.

## Keyboard map (visualizer mode)

| Key | Action |
| --- | --- |
| `1` … `9` | Select preset slot (interpolated transition) |
| `Space` | Random preset |
| `↑` / `↓` | Zoom bias out / in |
| `←` / `→` | Rotation bias counter/clockwise |
| `W` / `S` | Feedback (trail length) up / down |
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
| `Q` (desktop only) | Quit |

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

Current menu items: **Audio Output** (HDMI / Jack / Both, Linux only), **Auto Director**
(Off / On), **Show Tutorial**, **Close**. Audio *source* (synthetic / capture / PipeWire)
is chosen at launch (`--audio`) and isn't hot-swappable yet -- see docs/roadmap.md.

## First-boot setup wizard

A distinct graphical screen (dimmed backdrop, centered card, accent bar, progress dots --
not an ASCII overlay) shown once on first boot (and from *Menu → Show Tutorial*), walking
through the controls above one step per screen; **press any key to advance**. It won't
reappear automatically once completed (tracked in the persisted config,
docs/architecture.md#ui). This is our own in-app wizard, separate from and in addition to
any OS-level first-boot customization (hostname/Wi-Fi/SSH) done via Raspberry Pi
Imager's own dialog when flashing the card -- that's a different tool we don't control.
