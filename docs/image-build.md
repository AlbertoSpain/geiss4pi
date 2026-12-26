# Appliance Image Build

geiss4pi ships as a flashable SD-card image: boot the Pi, follow the on-screen tutorial,
done. This document describes the target design; implementation lands in Phase 6
([roadmap.md](roadmap.md)).

## Base and tooling

- **Base**: Raspberry Pi OS Lite (64-bit/arm64) — the officially recommended build for
  the Pi 3B and 3B+ (their Cortex-A53 cores are 64-bit capable; 32-bit is only for much older
  models). Full vc4 KMS driver, BlueZ, and PipeWire support, minimal footprint.
- **Builder**: [pi-gen](https://github.com/RPi-Distro/pi-gen), `bookworm-arm64` branch,
  with a custom stage (`image/stage-geiss4pi/`) layered after `stage2` in place of the
  desktop/recommended-software stages. Built locally via `image/build-image.sh` (Docker,
  `build-docker.sh`) — internal proof-of-concept for now, see
  [image/README.md#pi-gen-stage](../image/README.md#pi-gen-stage).

## Image contents (custom stage)

1. **Runtime packages**: `pipewire`, `wireplumber`, `libpipewire-0.3`, `bluez`,
   `libdrm`, `libgbm`, `libegl`, `libgles2`, `libinput`.
2. **geiss4pi binary + assets**: cross-compiled (arm64) engine, built-in presets,
   default config.
3. **systemd units**:
   - `geiss4pi.service` — starts the engine on `multi-user.target`, runs as a dedicated
     `geiss4pi` user in the `render`, `input`, `audio`, `video` groups (DRM master, evdev
     access — no root).
   - PipeWire + WirePlumber user services enabled for the `geiss4pi` user (linger).
4. **Bluetooth A2DP sink**: BlueZ configured discoverable/pairable on first boot with a
   friendly name (`geiss4pi`), auto-accept pairing (Just Works) toggleable in the menu;
   WirePlumber routes A2DP streams to the default sink monitor which the engine captures.
5. **Boot experience**: quiet boot (`quiet loglevel=0`, no rainbow splash, disabled
   getty on tty1), custom splash → engine takes over the display via DRM/KMS within a
   few seconds.
6. **config.txt**: `dtoverlay=vc4-kms-v3d`, `gpu_mem=128`, HDMI audio enabled,
   `dtoverlay=disable-wifi` (see [Networking model](#networking-model)).
7. **First boot**: filesystem expansion, unique hostname/BT name, then the in-engine
   tutorial ([controls.md](controls.md)).
8. **Robustness** (post-v1): optional read-only rootfs with overlayfs — appliances get
   their power cut, the SD card must survive it.

## Networking model

The appliance has no persistent network dependency: audio comes in over
Bluetooth A2DP, video goes out over HDMI/jack, and neither needs an IP
address. Onboard Wi-Fi is disabled permanently at the firmware level
(`dtoverlay=disable-wifi` in `config.txt`, set by `stage-geiss4pi/00-run.sh`)
rather than just left unconfigured — the Pi 3B+'s Wi-Fi and Bluetooth share
one antenna/radio, and running with Wi-Fi off measurably reduced A2DP
microcuts under render load (see the A2DP troubleshooting section in
[image/README.md](../image/README.md)). It also means there's no radio left
to accidentally associate with a network and expose the appliance.

RJ45 + DHCP covers the one case that does need a network: pulling new
presets/code from the repo. NetworkManager brings Ethernet up automatically
with no configuration (Raspberry Pi OS Bookworm default). The on-screen
menu's **Update From Repo** action runs `image/self-update.sh` (`git pull`
--ff-only, rebuild, `install.sh`) via a narrow sudoers whitelist
(`image/geiss4pi-sudoers`) — no SSH, no typing beyond confirming the menu
item. Usage: plug Ethernet in, open the menu, confirm, unplug once the
engine restarts itself (or the Pi reboots, if the update changed the audio
configuration). Building takes several minutes on a Pi 3; the visualizer keeps
running meanwhile and the menu row shows the progress, or which step failed.

## Audio routing model

PipeWire owns all audio. The engine always captures the **monitor of the default sink**,
so whatever plays (Bluetooth, local files, USB input routed to the sink) is what gets
visualized.

**Output routing (HDMI / 3.5mm jack / both) is a first-class setting, present from the
first Pi-targeted release** — not a later add-on. On first boot the image creates a
PipeWire **combined sink** (`geiss4pi-out`) made of the HDMI and analog jack ALSA sinks,
set as the default sink, so audio plays out of both by default. The on-screen menu
(*Settings → Audio Output*) lets the user pick `HDMI`, `Jack`, or `Both` at any time —
switching the PipeWire default sink / combined-sink membership, no restart required.

```
BT A2DP ─┐                      ┌─► HDMI ALSA sink   ─┐
USB in ──┼─► PipeWire graph ────┤                      ├─► (Both) combined sink
player ──┘        │             └─► Jack ALSA sink   ─┘        = default sink
                  └─► default-sink monitor ─► geiss4pi capture
```

Selecting `HDMI` or `Jack` alone simply points the default sink at that single ALSA
sink instead of the combined one; the engine's capture path (default-sink monitor) is
unaffected either way.

## Development install (before the image exists)

On a stock Raspberry Pi OS Lite (64-bit), building natively on the Pi itself (for a
permanent install follow the [README](../README.md) instead, which also upgrades
PipeWire):

```sh
sudo apt install --no-install-recommends \
  git cmake g++ pkg-config \
  libdrm-dev libgbm-dev libegl1-mesa-dev libgles2-mesa-dev \
  libsdl2-dev libsdl2-ttf-dev libcurl4-openssl-dev \
  libpipewire-0.3-dev libinput-dev pipewire pipewire-pulse wireplumber bluez \
  libspa-0.2-bluetooth pulseaudio-utils fonts-dejavu-core
git clone <repo> && cd geiss4pi
cmake -B build -DGEISS4PI_PLATFORM=SDL && cmake --build build -j2
./build/geiss4pi
```

There is no separate "KMS backend" to select: the same SDL backend targets both desktop
(GL 3.3 core) and the Pi (genuine GLES2), chosen at compile time per platform (see
docs/architecture.md#gfx). `SDL_VIDEODRIVER=kmsdrm` is what makes SDL render directly to
a DRM/KMS plane instead of needing X11/Wayland — the binary sets it itself when no
desktop session is present (and renices itself to 10), so a bare invocation just works.

Cross-compilation from an x86/ARM64 host uses the CMake toolchain file
`cmake/toolchain-arm64.cmake` against an arm64 sysroot (not yet validated against
a real sysroot -- see the file's own comments and docs/roadmap.md).

## Validation checklist (per release image)

- [ ] Flash → first boot → tutorial appears in < 30 s
- [ ] Phone pairs and streams; visuals react; HDMI audio plays
- [ ] 1080p output; sustained ≥ 55 fps (HUD), auto-fallback to 720p works
- [ ] Keyboard live controls and menu function
- [ ] Power-cut during operation → next boot is clean
