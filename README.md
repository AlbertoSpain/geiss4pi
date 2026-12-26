# geiss4pi

Real-time, audio-driven eye candy for the Raspberry Pi 3B and 3B+ — inspired by the legendary
[Geiss](https://www.geisswerks.com/geiss/index.html) Winamp plugin (now
[open source](https://github.com/geissomatik/geiss)).

geiss4pi turns a Raspberry Pi into a plug-and-play **music visualization appliance**:
stream music to it over Bluetooth, watch psychedelic visuals react on your TV over HDMI,
and steer the effects live with a keyboard — like a game, or like a VJ instrument for venues.

## See it in action

<p align="center">
  <a href="media/demo.mp4"><img src="media/demo.webp" alt="geiss4pi winding up through a build-up and cutting to a new scene on the drop" width="800"></a>
</p>

<p align="center"><b><a href="media/demo.mp4">▶ Watch the full demo with sound</a></b> (42 s, 10 MB)</p>

Rendered by the engine at the Pi's default settings (720p, medium quality, 30 fps), with
the auto director choosing every scene by ear.


<p align="center">
  <img src="media/menu.jpg" alt="geiss4pi settings menu over the live visualizer" width="800">
</p>

The on-screen menu makes the visualizer feel like a dedicated living-room appliance.


## Highlights

- **Geiss-style rendering engine** — the classic *draw waveform → warp the frame* feedback
  loop, reimplemented on the GPU with OpenGL ES 2.0 shaders (VideoCore IV friendly).
- **Flexible audio I/O** — Bluetooth A2DP sink, USB audio input, or system loopback via
  PipeWire; audio out over HDMI, 3.5mm jack, or both.
- **Live control** — Geiss-like keyboard mappings: switch presets, zoom, rotate, flash,
  cycle palettes, randomize — all in real time.
- **Preset system** — visual scenes described as JSON files, hot-swappable and interpolated.
- **AI artistic director** — three escalating levels:
  - **L1** pure DSP (FFT, beats, BPM, energy) drives automatic scene transitions;
  - **L2** a small local classifier (TFLite) detects genre/mood;
  - **L3** a remote LLM acts as an *artistic director*, sending high-level scene
    directives — never drawing pixels itself.
- **Appliance distribution** — a flashable SD-card image (pi-gen) that boots straight
  into the visualizer, with a simple on-screen configuration menu (Recalbox/Kodi style)
  and a first-boot tutorial.

## Install on a Raspberry Pi 3B or 3B+

This installs geiss4pi as a dedicated appliance on a stock **Raspberry Pi OS Lite
(64-bit)** system. You need a Pi 3B or 3B+ (both tested), a 16 GB or larger microSD card, HDMI display,
keyboard, network connection for installation, and a stable 5.1 V / 2.5 A power supply.

### 1. Write Raspberry Pi OS Lite

1. Download and open the official
   [Raspberry Pi Imager](https://www.raspberrypi.com/software/) on a computer with a
   microSD card reader.
2. Select **Raspberry Pi 3** as the device, then choose **Raspberry Pi OS Lite
   (64-bit)**. Use the Lite edition: geiss4pi renders directly through DRM/KMS and does
   not need a graphical desktop.
3. Select the microSD card. Writing the image erases everything currently on that card.
4. In **OS Customisation**, set:
   - a hostname, for example `geiss4pi`;
   - your administrator username and password;
   - locale, time zone, and keyboard layout;
   - Wi-Fi credentials, or plan to connect Ethernet;
   - **Remote Access → Enable SSH**, using either your password or a public key.
5. Write and verify the card, insert it into the Pi, connect HDMI and the network, then
   power it on. After the first boot, connect from your computer:

   ```sh
   ssh <your-user>@geiss4pi.local
   ```

   If `.local` name resolution is unavailable, use the Pi's IP address instead. See
   Raspberry Pi's [official headless setup guide](https://www.raspberrypi.com/documentation/computers/getting-started.html#headless-remote-setup)
   for more detail.

### 2. Install dependencies and build

Run the following commands on the Pi over SSH:

```sh
sudo apt update
sudo apt full-upgrade -y
sudo apt install --no-install-recommends -y \
  git cmake g++ pkg-config \
  libdrm-dev libgbm-dev libegl1-mesa-dev libgles2-mesa-dev \
  libsdl2-dev libsdl2-ttf-dev libcurl4-openssl-dev \
  libpipewire-0.3-dev libinput-dev \
  pipewire pipewire-pulse wireplumber bluez libspa-0.2-bluetooth \
  pulseaudio-utils rtkit fonts-dejavu-core python3-dbus python3-gi

git clone https://github.com/AlbertoSpain/geiss4pi.git
cd geiss4pi
cmake -B build -DGEISS4PI_PLATFORM=SDL
cmake --build build -j2   # more jobs can exhaust the Pi 3's 1 GB of RAM
```

Raspberry Pi OS normally enables the full KMS driver already. Check
`/boot/firmware/config.txt` (older releases use `/boot/config.txt`) and ensure these
settings appear once:

```text
dtoverlay=vc4-kms-v3d
gpu_mem=128
```

### 3. Install the appliance and reboot

From the cloned repository:

```sh
cd ~/geiss4pi
sudo ./image/install.sh
sudo ./image/upgrade-pipewire.sh
sudo reboot
```

The installer creates the dedicated `geiss4pi` service user, installs the binary and
presets under `/opt/geiss4pi`, configures Bluetooth A2DP and the PipeWire audio stack,
enables realtime audio priority, and starts geiss4pi automatically at boot.

`upgrade-pipewire.sh` replaces the PipeWire 1.4 that Raspberry Pi OS "trixie" ships with
version 1.6 from the official Debian backports. Without it everything works, but
Bluetooth music wobbles or skips slightly every so often
([why](image/README.md#troubleshooting-small-tugs-in-the-music)). It only needs to run
once, can be undone with `--revert`, and on any other OS release it stops without
changing anything.

After reboot, use a keyboard connected to the Pi to complete the on-screen setup wizard
and pair the phone that will stream music. Confirm the installation over SSH with:

```sh
systemctl is-active geiss4pi.service
git -C ~/geiss4pi remote get-url origin
```

The expected results are `active` and
`https://github.com/AlbertoSpain/geiss4pi.git`. Once installed, the settings menu's
**Update From Repo** action pulls, rebuilds, and reinstalls the latest public version.
It leaves the system's PipeWire packages alone, so on a Pi installed before
`upgrade-pipewire.sh` existed, run that script once over SSH.
See [image/README.md](image/README.md) for maintenance and audio troubleshooting, and
[docs/testing-on-pi.md](docs/testing-on-pi.md) for detailed hardware validation.

## VJ quick guide

The keyboard turns geiss4pi into a live visual instrument. These controls apply while
the visualizer is on screen; when the settings menu is open, the same keys navigate the
menu instead.

| Goal | Keys |
| --- | --- |
| Choose a scene | `1`–`9` presets, `0` preset 10, `N`/`P` next/previous, `Space` random |
| Shape the motion | Arrows zoom/rotate, `W`/`S` feedback (trail length), `F` flash |
| Change the look | `C` palette, `V` waveform, `E` effect family, `K` mirror/kaleidoscope, `[`/`]` density |
| Control the session | `A` auto director, `R` reset live overrides, `Tab` diagnostics HUD, `Esc` settings, `Shift`+`Q` quit |

**Important: most live adjustments are sticky.** Zoom, rotation, feedback, palette,
waveform, effect, mirror, and density changes remain active when presets change —
including changes made by the auto director. For example, after pressing `E` or `K`,
new presets keep that effect family or mirror style while their other parameters change.

Press **`R`** at any time to clear every live override and return fully to the current
preset's intended look. Overrides are session-only: restarting geiss4pi also clears them.

With **Auto Director** enabled, scenes follow the song: it cuts on drops, calms down in
breakdowns, winds up through build-ups and otherwise moves on at the end of a phrase,
always on the beat. *Scene Change* in the menu can add a time limit on top. A useful VJ workflow is to let the director
choose scenes, intervene temporarily with the live controls, then press `R` to hand the
complete look back to the presets. See [docs/controls.md](docs/controls.md) for the full
control model.

## Architecture at a glance

```
Audio (BT A2DP / USB / loopback)
   → PipeWire capture
   → Analysis (FFT bands, beat, BPM, energy)
   → MusicalState
   → Director (L1 rules / L2 classifier / L3 LLM)
   → SceneState (presets, interpolated)
   → Render engine (C++ / OpenGL ES 2.0, feedback warp)
   → HDMI
```

The director layer only mutates a *scene state*; the engine renders it deterministically
at 60 fps. This separation lets the "brain" be swapped (local rules, local model, remote
LLM) without touching the renderer. See [docs/architecture.md](docs/architecture.md).

## Documentation

| Document | Contents |
| --- | --- |
| [docs/vision.md](docs/vision.md) | Goals, inspiration, target experience |
| [docs/architecture.md](docs/architecture.md) | System design, modules, data flow, threading |
| [docs/presets.md](docs/presets.md) | Preset JSON schema and semantics |
| [docs/controls.md](docs/controls.md) | Keyboard mappings and live-control model |
| [docs/ai-director.md](docs/ai-director.md) | The three director levels and the scene-directive protocol |
| [docs/image-build.md](docs/image-build.md) | Building the appliance SD image (pi-gen) |
| [docs/testing-on-pi.md](docs/testing-on-pi.md) | Step-by-step: flash, build, and test on real Pi 3B / 3B+ hardware |
| [docs/roadmap.md](docs/roadmap.md) | Development phases and status |

## Building (development, desktop)

The engine runs on a desktop (macOS/Linux) using an SDL2 backend for fast iteration —
no Raspberry Pi required during development.

```sh
# Prerequisites: CMake ≥ 3.16, a C++17 compiler, and:
#   macOS:  brew install sdl2 sdl2_ttf curl
#   Debian/Raspberry Pi OS: apt install libsdl2-dev libsdl2-ttf-dev libcurl4-openssl-dev \
#                                        libpipewire-0.3-dev libgles2-mesa-dev libegl1-mesa-dev
cmake -B build -DGEISS4PI_PLATFORM=SDL
cmake --build build -j
./build/geiss4pi                     # synthetic test audio (120 BPM)
./build/geiss4pi --audio capture      # real audio from the default capture device
./build/geiss4pi --audio pipewire     # Linux only: whatever plays on the default sink
```

`"quality": "low|medium|high"` (config.json, or `--quality` for one run) picks the
internal render resolution as a fraction of the actual display mode (1/3, 1/2, or
native capped at 1080p). The upscale is always bilinear, so lower settings look
softly blurred, never pixelated. Defaults: `high` on desktop, `medium` on the Pi
(e.g. 960×540 → 1920×1080).

On the Raspberry Pi, a bare `./build/geiss4pi` is enough: with no desktop session
around, the binary selects `SDL_VIDEODRIVER=kmsdrm` itself (and renices itself to
10 so audio wins over visuals) — an explicit `SDL_VIDEODRIVER` still overrides.
It renders
directly via DRM/KMS (no X11/desktop); see [docs/image-build.md](docs/image-build.md)
and [image/README.md](image/README.md) for the current manual-install path (a fully
automated flashable image is future work, see [docs/roadmap.md](docs/roadmap.md)).

## Recommended hardware setup (Pi 3B / 3B+)

- **In**: phone → Bluetooth A2DP → Pi
- **Out**: HDMI (video + audio) → TV
- **Control**: USB or Bluetooth HID keyboard

The Pi 3 has a single Bluetooth radio; A2DP in + A2DP out simultaneously is possible
but not recommended. See [docs/vision.md](docs/vision.md) for the supported setups.

## License

geiss4pi is licensed under the [GNU General Public License v3.0](LICENSE).
Geiss is a spiritual inspiration; no Geiss code is reused.
