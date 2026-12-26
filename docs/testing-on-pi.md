# Testing geiss4pi on a Raspberry Pi 3B+

A practical, step-by-step checklist for the first real-hardware run. Nothing in this
document has been validated on actual Pi hardware yet (everything so far was only
built/run on macOS) — expect to hit a few rough edges, and see
[Troubleshooting](#troubleshooting) for the most likely ones. Please report back
whatever you find; the code is written to spec but real hardware always surfaces
surprises.

## 0. What you need

- Raspberry Pi 3B+, a microSD card (8 GB+), a display with HDMI, a USB or Bluetooth
  keyboard, and a phone (or another device) to stream audio to it over Bluetooth.
- A computer to flash the SD card with [Raspberry Pi Imager](https://www.raspberrypi.com/software/).

## 1. Flash the OS

1. Open Raspberry Pi Imager, choose **Raspberry Pi OS Lite (64-bit)** -- make sure it's
   the **Lite** edition, *not* plain "Raspberry Pi OS" (which includes a desktop). The
   Pi 3B+'s Cortex-A53 cores are 64-bit capable and this is the officially recommended
   build for it -- 32-bit is now only intended for very old models (Pi 1, Pi 2, Zero).
   An earlier version of this guide suggested 32-bit for supposedly better GLES2/vc4
   driver support; that reasoning was wrong (an outdated assumption, not a real
   constraint) and has been corrected.

   **Why Lite matters here**: geiss4pi takes over the display directly via DRM/KMS
   (`SDL_VIDEODRIVER=kmsdrm`). A desktop environment (X11/Wayland) competes for that
   same resource -- normally only one process can be "DRM master" at a time, so with a
   desktop auto-starting on boot, geiss4pi will fail to acquire the display. If you
   already installed the Desktop edition by mistake (easy to do -- Imager's default
   selection isn't always Lite) you don't need to reflash: just disable the display
   manager and boot to console instead:

   ```sh
   sudo systemctl set-default multi-user.target
   sudo reboot
   ```

   This is also the *correct* permanent state for the appliance, not just a
   workaround -- our own systemd unit (`image/geiss4pi.service`) is written to run
   under `multi-user.target` (see [image/README.md](../image/README.md)).
2. Before writing, click the gear icon (⚙) to open **OS customization** and set:
   - hostname (e.g. `geiss4pi`)
   - enable SSH (password or your public key)
   - Wi-Fi (only needed if you won't use Ethernet to reach it over SSH — audio itself
     will come in over Bluetooth, not Wi-Fi)
   - locale/keyboard layout
   
   This is Raspberry Pi Imager's own setup dialog — a separate tool we don't control,
   distinct from geiss4pi's own first-boot wizard (docs/controls.md#first-boot-setup-wizard),
   which runs later, on the Pi itself, the first time geiss4pi starts.
3. Write the image, boot the Pi, and SSH in: `ssh <user>@<hostname>.local` (or its IP).

## 2. Install build dependencies

```sh
sudo apt update
sudo apt install --no-install-recommends -y \
  git cmake g++ pkg-config \
  libdrm-dev libgbm-dev libegl1-mesa-dev libgles2-mesa-dev \
  libsdl2-dev libsdl2-ttf-dev libcurl4-openssl-dev \
  libpipewire-0.3-dev libinput-dev pipewire pipewire-pulse wireplumber bluez \
  libspa-0.2-bluetooth pulseaudio-utils rtkit fonts-dejavu-core
```

## 3. Enable the GPU driver

Edit `/boot/firmware/config.txt` (older images: `/boot/config.txt`) and make sure this
is present (add it if missing):

```
dtoverlay=vc4-kms-v3d
gpu_mem=128
```

Reboot after changing this: `sudo reboot`.

## 4. Build geiss4pi

```sh
git clone https://github.com/AlbertoSpain/geiss4pi.git
cd geiss4pi
cmake -B build -DGEISS4PI_PLATFORM=SDL
cmake --build build -j2
```

If this fails, it's almost certainly a GLES2/header issue — see
[Troubleshooting](#troubleshooting) and send me the exact compiler error.

> **Two ways to test from here.** This guide continues with the *manual* flow: you
> run the binary yourself over SSH, and none of the appliance provisioning
> (`image/first-boot.sh`, the pairing agent, `bt-helper.sh`) is installed or runs
> automatically -- ideal for validating the engine itself. If you want to test the
> full appliance experience instead (including the setup wizard's live Pairing
> step, which needs `bt-helper.sh` in `/opt/geiss4pi/`), do the provisioning in
> [image/README.md](../image/README.md) (step 9 below) *before* the first run.

## 5. First manual run

Run it directly from the SSH session, with the display attached to HDMI:

```sh
./build/geiss4pi
```

No environment or `nice` needed: with no desktop session around, the binary
selects `SDL_VIDEODRIVER=kmsdrm` itself and renices itself to 10 (audio must
win over visuals), exactly like the systemd unit does. An explicit
`SDL_VIDEODRIVER=...` on the command line still overrides.

What should happen:
- The HDMI display should switch to the visualizer directly (no desktop, no X11).
- On first run, the graphical setup wizard should appear (dimmed backdrop, centered
  card — see docs/controls.md#first-boot-setup-wizard). Press any key to step through
  it, or `Esc` to skip.
- With no audio playing yet, it defaults to a synthetic 120 BPM test signal unless
  PipeWire was found at build time (check the "Audio source: ..." line printed over
  SSH), in which case it tries to capture the default sink's monitor instead.

If you see a black screen or the program exits immediately, check the printed error
and see [Troubleshooting](#troubleshooting).

## 6. Test real audio input

1. Pair your phone over Bluetooth. **In the manual flow nothing has made the Pi
   discoverable automatically** (`image/first-boot.sh` only runs if you installed
   the appliance services -- step 9). So either: complete the wizard's Pairing
   step, which keeps the Pi discoverable while it's on screen (needs
   `bt-helper.sh` provisioned, see the note above step 5); or do it by hand:
   `bluetoothctl` → `power on`, `agent on`, `discoverable on`, `pairable on`,
   then pair from the phone (or `pair <MAC>`, `trust <MAC>`, `connect <MAC>`).
2. In `raspi-config` or via `wpctl`/`pactl`, make sure the Bluetooth A2DP sink becomes
   the default PipeWire sink once connected.
3. Play music from the phone. If the engine was built with PipeWire support
   (`--audio pipewire`, or the default if PipeWire was detected at build time), the
   visuals should react to it directly — no extra routing needed, since it captures
   *whatever* is playing on the default sink.
4. If it's not reacting, force it explicitly: `./build/geiss4pi --audio pipewire` and
   check the console for PipeWire connection errors.

## 7. Test audio output routing (HDMI / jack / both)

```sh
./build/geiss4pi --audio-output hdmi   # or: jack | both (default)
```

This shells out to `pactl` (see `src/audio/AudioOutput.cpp`) to find sinks whose name
contains "hdmi" / "analog"/"headphone" and set the default sink (or create a combined
sink for "both"). **Sink names are a heuristic and have never been checked against a
real Pi's actual `pactl list short sinks` output** — if routing doesn't work, run that
command and send me the output so the substring matching can be corrected.

## 8. Test live controls

**Requires a keyboard physically attached to the Pi (USB or Bluetooth) -- typing over
the SSH session does nothing here.** geiss4pi reads keyboard input directly via
evdev/libinput on the Pi itself, not through the SSH pty, so remote keystrokes never
reach it.

- `1`-`9` switch presets, `Space` picks a random one.
- `E` cycles effect type, `K` cycles mirror/kaleidoscope, `[`/`]` change density.
- `A` toggles the automatic director; `Tab` toggles the on-screen HUD (off by default —
  see docs/controls.md#on-screen-hud).
- `Esc` opens the settings menu (Audio Output, Auto Director, Replay Setup Wizard, Close).

## 9. Run as a boot-time service (optional, once the above works)

Follow [image/README.md](../image/README.md) to install it as a systemd service that
starts automatically on boot, no login required.

## 10. Performance check

Press `Tab` to show the HUD — it now includes an `fps: NN (M.M ms)` reading (an
exponential moving average of frame time), updated a few times a second. You don't
need the HUD or a terminal attached to the display, though: every 5 seconds the
process also prints a line to stdout (visible over the SSH session you're already
using to run it):

```
[perf] avg=16.7ms (60 fps) worst=17.9ms
```

`avg` is the same EMA as the HUD; `worst` is the single slowest frame seen in that
5-second window (then reset), which is what actually shows up as a stutter even when
the average looks fine. Watch this for a bit with music playing, across a few
presets (`1`-`9`) and effect types (`E`) — if `avg` fps is well under 60 or `worst`
spikes far above `avg`, that's the Pi 3B+'s VideoCore IV struggling with that
effect/preset; note which one in your report (see docs/pi-perf-notes.md once it
exists, or just mention it when reporting back).

## Troubleshooting

| Symptom | Likely cause | What to check / send back |
| --- | --- | --- |
| `cmake` fails on `pkg_check_modules` | missing `-dev` package | which module failed, `apt list --installed \| grep <lib>` |
| Compile errors in `Renderer.cpp`/`Shaders.h` about undeclared GL symbols/enums | GLES2 header differences not anticipated (`GlHeaders.h`, `GEISS4PI_GL_CORE`) | full compiler error — this is the most likely real bug on first Pi build |
| `SDL_CreateWindow`/`SDL_GL_CreateContext` fails | `vc4-kms-v3d` not enabled, or user not in `video`/`render` groups | `dmesg \| grep drm`, `groups $USER`, contents of `/boot/firmware/config.txt` |
| Desktop/login screen appears when HDMI is connected, or app fails to grab the display | Desktop edition installed instead of Lite (X11/Wayland holds the DRM device) | `sudo systemctl set-default multi-user.target && sudo reboot` -- no reflash needed |
| Black screen, no crash | wrong `SDL_VIDEODRIVER`, or HDMI not detected | try `SDL_VIDEODRIVER=kmsdrm SDL_DEBUG=1 ./build/geiss4pi`, check `tvservice -s` (if present) |
| No audio reacting | PipeWire not capturing the right sink, or `--audio pipewire` not selected | console output for "Audio source: ...", `pactl list short sinks`, `wpctl status` |
| Compile succeeds but `PipeWireSource.cpp` isn't in the build | `libpipewire-0.3-dev` not found by pkg-config at configure time | re-run `cmake -B build` and check for the "PipeWire found"/"not found" line |
| `AudioOutput: 'pactl' not available` | `pulseaudio-utils` package missing (only added to `image/packages.txt` recently) | `sudo apt install -y pulseaudio-utils` |
| Audio output routing does nothing | sink name substring mismatch (see step 7) | `pactl list short sinks` output |
| `bluetoothctl`: `Failed to set discoverable on: org.bluez.Error.Failed`, or `Powered: no` that won't turn on | Bluetooth adapter soft-blocked by rfkill (confirmed on a real Pi 3B+: it can ship this way, and systemd-rfkill persists the block across reboots) | `rfkill list bluetooth`; fix with `sudo rfkill unblock bluetooth`, then `sudo systemctl restart bluetooth` and retry |
| Phone *pairs* but then fails to *connect* (audio never starts) | `libspa-0.2-bluetooth` missing -- PipeWire has no Bluetooth plugin, so no A2DP sink profile is offered and the phone's audio connection is refused (confirmed on a real Pi 3B+) | `sudo apt install -y libspa-0.2-bluetooth && systemctl --user restart pipewire wireplumber pipewire-pulse`, then forget + re-pair from the phone |
| Everything installed and running, but `bluetoothctl show` lists no `Audio Sink` UUID and phones still can't connect audio | WirePlumber only enables Bluetooth for the logind session *active on the local seat* -- over SSH / headless there is none, so the bluez monitor never starts (confirmed on a real Pi 3B+, WirePlumber 0.5.8) | install `image/wireplumber-bluez-headless.conf` to `/etc/wireplumber/wireplumber.conf.d/` (disables seat-monitoring), `systemctl --user restart wireplumber`, re-check for the `Audio Sink` UUID |
| Bluetooth audio is stable until geiss4pi runs, then drops/disconnects (confirmed on a real Pi 3B+: music held fine with the visualizer stopped) | Renderer at full tilt starves PipeWire's audio threads -- they have no realtime priority without rtkit | `sudo apt install -y rtkit`, then `systemctl --user restart pipewire wireplumber pipewire-pulse`; when running as a service, `image/geiss4pi.service` also sets `Nice=10` so audio wins over visuals; try `--quality low` if it persists |
| Music wobbles or skips slightly every so often without going silent, whatever the Quality/FPS settings | PipeWire 1.4's self-resizing Bluetooth buffer, not render load (confirmed on a real Pi 3B+) | `sudo ./image/install.sh && sudo ./image/upgrade-pipewire.sh && sudo reboot` -- see [image/README.md](../image/README.md#troubleshooting-small-tugs-in-the-music) |
| Bluetooth drops *only under GPU load* even with rtkit, "like the phone is out of range" while sitting next to the Pi; undervoltage warnings on the attached display | **Power supply.** Rendering spikes current draw; when voltage sags below 4.63V the combo Wi-Fi/BT radio is the first thing to degrade. This was the actual root cause of the A2DP dropouts on the test Pi 3B+ (rtkit and Nice were real but secondary fixes). Undervoltage also downclocks CPU/GPU, so any `[perf]` numbers measured this way are invalid | `vcgencmd get_throttled` (anything but `0x0` = confirmed; bit 0 = undervolted right now, bit 16 = has been since boot), `dmesg \| grep -i voltage`. Fix physically: official 5.1V/2.5A supply (3B+) and a short, thick USB cable -- generic phone chargers/cables are the usual culprit. `--quality low` draws less power as a stopgap |
| Phone disconnects from Bluetooth after a while | Pi 3's onboard BT (BCM43438 over UART) is weak/interference-prone; not something geiss4pi's code controls | `journalctl -u bluetooth -f` while it happens, `dmesg \| grep -i blue`, try moving the phone closer / away from the HDMI cable and Wi-Fi router (2.4GHz interference) |
| `journalctl -u bluetooth` shows `Unable to get io data for Hands-Free unit: getpeername: Transport endpoint is not connected` + `avdtp.c:stream_rej_to_err() Too small packet for stream_rej` | Phone negotiating HFP/HSP (call audio) alongside A2DP; bluetoothd has no telephony backend so it fails repeatedly and was observed to disrupt the A2DP media stream too | let `first-boot.sh` install the A2DP-only override (it auto-detects the real bluetoothd path), or apply it by hand -- see `image/bluetooth-a2dp-only.conf` for the exact commands |
| `journalctl -u bluetooth` shows `src/device.c:new_auth() No agent available for request type N` / `device_request_passkey: Operation not permitted`, phone disconnects after pairing/reconnecting | No persistent pairing agent registered -- `bluetoothctl agent on` only lasts for that shell session; once closed, BlueZ has nothing to answer confirmation/passkey requests, so the handshake fails | install and enable `geiss4pi-bt-agent.service` (see `image/bt-agent.py`) -- a permanent auto-confirm agent (DisplayYesNo: the phone shows a 6-digit code to confirm, the Pi auto-accepts); `systemctl status geiss4pi-bt-agent` should show it running. It needs the script copied to `/opt/geiss4pi/bt-agent.py` **and** `python3-dbus` + `python3-gi` installed (they're in `image/packages.txt` but not in this guide's build-dependency list) |
| `bluetooth.service` fails to (re)start after applying the A2DP-only override, exit code 203 | The `ExecStart=` path baked into the drop-in doesn't match the real bluetoothd location on this image | `sudo rm -f /etc/systemd/system/bluetooth.service.d/override.conf && sudo systemctl daemon-reload && sudo systemctl restart bluetooth` to recover immediately, then `systemctl cat bluetooth.service \| grep ExecStart` / `which bluetoothd` / `dpkg -L bluez \| grep 'bin/bluetoothd$'` to find the correct path and rebuild the override with it (current `first-boot.sh` auto-detects this so it shouldn't recur) |
| Nothing plays over HDMI even though audio is captured/visuals react | HDMI sink not selected as default, or TV/monitor doesn't accept PCM audio over HDMI | `pactl list short sinks` (send the output), `pactl info \| grep 'Default Sink'`, confirm the display accepts audio; try `./build/geiss4pi --audio-output hdmi` explicitly |
| Choppy/slow visuals | Pi 3B's VideoCore IV (GLES2) is genuinely weak for multi-pass feedback shaders; internal render resolution defaults to half the display mode on GLES builds (`"quality": "medium"`, e.g. 960x540 on a 1080p TV; try `"quality": "low"` in config.json for 1/3 — the upscale is always a soft bilinear blur, never visible pixels) but there's still no automatic perf fallback (docs/roadmap.md) | set `"quality": "low"` in `/var/lib/geiss4pi/config.json` and restart; lower `density` live with `[`, note which effect/preset, `Tab` HUD screenshot if possible |

Please send me: the exact command you ran, full console output, and (if it's a build
error) the full compiler error text — that's enough for me to fix it without needing
hardware access myself.
