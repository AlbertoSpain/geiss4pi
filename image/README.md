# Appliance image scaffold

This directory holds the concrete artifacts referenced by
[docs/image-build.md](../docs/image-build.md): package list, systemd units,
first-boot provisioning, and the `stage-geiss4pi/` pi-gen stage that turns all
of it into a flashable image. **Status: internal proof-of-concept** -- see
docs/roadmap.md Phase 6. Two ways to get a running appliance:

- **Manual install**, on a stock Raspberry Pi OS Lite system you already
  flashed yourself -- see [Install / update from a checkout](#install--update-from-a-checkout)
  below.
- **Flashable image**, built locally with `image/build-image.sh` (needs
  Docker) -- see [pi-gen stage](#pi-gen-stage) below.

Once a Pi is running either way, it never needs a persistent network
connection: plug Ethernet (DHCP, no configuration) only when using the
on-screen menu's *Update From Repo*, then unplug.

## Files

| File | Purpose |
| --- | --- |
| `packages.txt` | Runtime `apt` packages (PipeWire, BlueZ, DRM/GLES2, SDL2, curl, fonts) |
| `geiss4pi.service` | systemd unit: runs the engine on boot, no desktop, as an unprivileged user |
| `geiss4pi-first-boot.service` + `first-boot.sh` | One-time Bluetooth naming/discoverability setup, A2DP-only bluetoothd override |
| `bluetooth-a2dp-only.conf` | Reference/manual-fallback template only -- first-boot.sh generates the real override.conf at runtime after detecting the actual bluetoothd path (see file for why) |
| `bt-agent.py` + `geiss4pi-bt-agent.service` | Persistent auto-confirming pairing agent (DisplayYesNo: the phone shows a 6-digit confirm code, the Pi side auto-accepts; systemd service, not one-shot) -- without it, pairing/reconnection requests that need any confirmation fail once no interactive `bluetoothctl` session is around to answer them (see file for the real-hardware symptom) |
| `bt-helper.sh` | bluetoothctl wrapper used by the setup wizard's live Pairing step (discoverable-on/off, status) -- keeps all BlueZ interaction out of the C++ so it's editable/testable over SSH (docs/controls.md#first-boot-setup-wizard) |
| `wireplumber-bluez-headless.conf` | WirePlumber drop-in that disables logind seat-monitoring -- without it, no A2DP endpoint is ever registered on a headless system, so phones pair but can't connect audio (see file for the real-hardware symptom) |
| `geiss4pi-sudoers` | sudoers drop-in letting the unprivileged service user run `systemctl poweroff`/`reboot` (*Shut Down*) and `self-update.sh` (*Update From Repo*) (install to `/etc/sudoers.d/geiss4pi`, mode 0440) |
| `self-update.sh` | Appliance self-update: `git pull` + rebuild + `install.sh` on whichever checkout the running install came from (`/opt/geiss4pi/src-path`, recorded by install.sh), invoked from the on-screen menu's *Update From Repo*; the menu row shows its progress and `/opt/geiss4pi/update.log` has the details. Runs detached as `geiss4pi-self-update.service` (it has to outlive the service it replaces) and reboots the Pi when the audio-stack config changed |
| `wireplumber-alsa-headroom.conf` | ALSA headroom + no sink suspend -- fixes the vc4 HDMI sink's constant xruns under render load (see file for the real-hardware `pw-top` evidence; Jack-only output was verified clean, HDMI needed double headroom) |
| `pipewire-appliance.conf` | Forces a >= 2048-sample quantum (nothing here needs low latency; fatter cycles buy scheduling slack next to a GPU-saturating renderer) and lets the graph run at the stream's native 44.1kHz so the CPU-heavy resampler drops out of the A2DP path |
| `systemd-user-rt-limits.conf` | LimitRTPRIO/LimitMEMLOCK drop-in for the pipewire/pipewire-pulse/wireplumber *user* services, so their data threads can go SCHED_FIFO (install to `/etc/systemd/user/{pipewire,pipewire-pulse,wireplumber}.service.d/`). pipewire-pulse matters because it hosts the HDMI+jack combined sink |
| `security-limits-audio.conf` | PAM hard caps (`@audio` rtprio/memlock) that make the drop-in above applicable -- an unprivileged user manager cannot exceed its own hard limits (install to `/etc/security/limits.d/`) |
| `systemd-user-audio-appliance-only.conf` | `ConditionUser=geiss4pi` drop-in for the PipeWire/WirePlumber user units *and their sockets*: an interactive SSH/console login must not socket-activate a second audio stack that fights the appliance session over ALSA devices and the BlueZ media registration (heard on hardware as A2DP cutting out the moment `pw-top`/`pactl` ran over SSH) |
| `upgrade-pipewire.sh` | Run once per install: reversible (`--revert`) upgrade to PipeWire 1.6 from Debian backports (trixie only), needed for the fixed Bluetooth buffer, see [small tugs](#troubleshooting-small-tugs-in-the-music) |
| `install.sh` | Idempotent install/update script -- automates every provisioning step below from a built checkout |

## Install / update from a checkout

On a stock Raspberry Pi OS Lite (64-bit) with the engine already built (see
[docs/image-build.md](../docs/image-build.md#development-install)), one command
covers both first install and every subsequent update:

```sh
cd ~/geiss4pi && git pull && cmake --build build -j2 && sudo ./image/install.sh
```

On a first install, also run `sudo ./image/upgrade-pipewire.sh` once before
rebooting: `install.sh` configures a fixed Bluetooth buffer that the stock PipeWire
1.4 ignores (see [small tugs](#troubleshooting-small-tugs-in-the-music)).

`install.sh` is idempotent: it creates the user if missing, syncs the binary,
presets, helper scripts, systemd units, PipeWire/WirePlumber drop-ins and the
sudoers whitelist, restarts the service, and tells you when a reboot is needed
(audio-stack drop-ins changed). The steps below are the same thing spelled out
by hand, kept as reference:

```sh
sudo xargs -a image/packages.txt apt install --no-install-recommends -y

sudo useradd -r -m -G render,input,audio,video geiss4pi || true
sudo mkdir -p /opt/geiss4pi
sudo cp build/geiss4pi image/first-boot.sh image/bt-agent.py image/bt-helper.sh /opt/geiss4pi/
sudo chmod +x /opt/geiss4pi/geiss4pi /opt/geiss4pi/first-boot.sh /opt/geiss4pi/bt-helper.sh
sudo cp -r presets /opt/geiss4pi/presets
sudo chown -R geiss4pi:geiss4pi /opt/geiss4pi

sudo mkdir -p /etc/wireplumber/wireplumber.conf.d /etc/pipewire/pipewire.conf.d
sudo cp image/wireplumber-bluez-headless.conf image/wireplumber-alsa-headroom.conf \
        /etc/wireplumber/wireplumber.conf.d/
sudo cp image/pipewire-appliance.conf /etc/pipewire/pipewire.conf.d/

sudo install -m 0440 image/geiss4pi-sudoers /etc/sudoers.d/geiss4pi

sudo cp image/geiss4pi.service image/geiss4pi-first-boot.service image/geiss4pi-bt-agent.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now geiss4pi-first-boot.service geiss4pi-bt-agent.service geiss4pi.service
```

Enable the vc4 KMS driver in `/boot/firmware/config.txt` if not already active:

```
dtoverlay=vc4-kms-v3d
gpu_mem=128
```

Check status/logs with `systemctl status geiss4pi` and `journalctl -u geiss4pi -f`.

When updating an existing install after the unit files change in the repo,
re-copy them and reload:

```sh
sudo cp image/geiss4pi.service /etc/systemd/system/
sudo systemctl daemon-reload && sudo systemctl restart geiss4pi
```

## Troubleshooting: A2DP audio drops while the visualizer runs

Symptom: Bluetooth audio stutters/cuts with `geiss4pi` running and is clean the
moment the process is killed, even on a good PSU. Two mechanisms, both addressed
by `geiss4pi.service` (`LimitRTPRIO`/`LimitMEMLOCK` + `CPUAffinity`, see comments
in the unit):

1. The engine's PipeWire capture stream is a node in the audio graph — every
   audio cycle waits for its callback. If that thread isn't SCHED_FIFO it
   inherits the process's nice 10 and arrives late under render load.
2. Render load on core 0 delays IRQ servicing for the UART that carries
   Bluetooth HCI, starving the radio link itself.

To confirm which one you're seeing (over SSH, while music is playing and cutting).
NOTE: the audio session belongs to the `geiss4pi` user — plain `pw-top`/`pactl`
from an admin login sees an empty per-user graph (and, before the
appliance-only drop-in, would even spawn a competing stack). Target the
appliance session explicitly:

```sh
# Is anything NOT realtime that should be? Look for cls TS (timeshare) vs
# FF/RR on pipewire, wireplumber and the geiss4pi data thread ("data-loop"/
# "geiss4pi-pipewi"):
ps -eLo pid,tid,cls,rtprio,ni,comm | grep -Ei 'pipewire|wireplumber|geiss'

# Graph health, in the APPLIANCE session: ERR counts xruns per node; QUANT
# >= 1024 is comfortable, <= 256 means something is forcing tiny cycles:
sudo XDG_RUNTIME_DIR=/run/user/$(id -u geiss4pi) pw-top -b -n 10

# Same for any pactl inspection:
sudo XDG_RUNTIME_DIR=/run/user/$(id -u geiss4pi) pactl list short sinks

# Rule out thermal/undervoltage throttling (0x0 = clean):
vcgencmd get_throttled && vcgencmd measure_temp
```

Two cheap things to check first:

- **Is the build optimized?** `grep CMAKE_BUILD_TYPE build/CMakeCache.txt` must say
  `Release`. Checkouts older than that default were built at `-O0`.
- **Is "Both" needed?** *Menu → Audio Output* defaults to HDMI + jack, which adds a
  mixing/resampling stage and a second clock domain to the playback path. If only
  one output is connected, select just that one.

If drops persist with the updated unit, retest with a lower render load
(*Menu → Quality → Low*, or the `quality` key in
`/var/lib/geiss4pi/config.json`) — if that fixes it, the remaining bottleneck is
memory bandwidth / IRQ latency and the internal resolution should stay lower
on the 3B+.

**On a 1080p TV, also cap the video mode at 720p.** The GPU and CPU share the
Pi's SDRAM bandwidth, and at 1080p both the present pass (the fullscreen
upscale blit, every frame) and the display scanout DMA itself burn ~2.3x the
bandwidth of 720p — a constant drain that competes with the audio threads
regardless of the Quality setting (the internal render resolution also derives
from the display mode, so Low becomes 424x240 instead of 640x360). The picture
difference on a TV across the room is negligible for this content (smooth
glows; the bilinear upscale reads as intentional blur). With the KMS driver
the mode is forced on the kernel command line — append to the single line of
`/boot/firmware/cmdline.txt` (older images: `/boot/cmdline.txt`):

```
video=HDMI-A-1:1280x720@60D
```

and reboot. Revert by removing the token.

**Confirmed on real hardware (Pi 3B+, 2026-07)**: with the RT/affinity unit in
place, `pw-top` showed the graph itself healthy (all BUSY in the µs range,
`geiss4pi-capture` at ERR=0) but the **vc4 HDMI sink accumulating xruns
(~0.7/s)** while the analog sink stayed clean — mechanism 3: the HDMI audio
FIFO shares the HDMI peripheral with the video scanout the renderer drives at
60fps. That is what `wireplumber-alsa-headroom.conf` and
`pipewire-appliance.conf` fix (see the provisioning block above); reboot after
installing them. Verify with `pw-top`: the HDMI sink's ERR counter must stay
flat while the visualizer runs.

## Troubleshooting: small tugs in the music

Symptom: every so often the music wobbles or skips slightly without going silent,
and changing Quality/FPS makes no difference. That is not render load but
PipeWire's Bluetooth receive buffer, which in the 1.4.2 shipped by Raspberry Pi OS
trixie resizes itself by speeding playback up and then runs out of margin. Confirmed
fixed on a real Pi 3B+ (2026-12). Once `install.sh` has installed the current drop-ins:

```sh
sudo ./image/upgrade-pipewire.sh && sudo reboot   # undo: --revert
```

To check that the fixed buffer is in use, with music playing (`target` should read
11025; `underrun` lines are actual gaps, `corr` is the speed correction):

```sh
G="sudo -u geiss4pi XDG_RUNTIME_DIR=/run/user/$(id -u geiss4pi)"
$G wpctl set-log-level '2,spa.bluez5.source.media:4'
sudo journalctl -f _UID=$(id -u geiss4pi) | grep -E 'target:|underrun|lost'
$G wpctl set-log-level 2                          # when done
```

If tugs continue with a steady buffer and no `underrun`, look for `lost packets`:
those are dropped by the phone or the radio link (distance, Wi-Fi sharing the
antenna, power supply).

## Pi-gen stage

`stage-geiss4pi/` automates the manual install above (plus Wi-Fi being
permanently disabled and a forced 720p mode, see below) into a flashable
`.img`, layered after pi-gen's `stage2` (base Raspberry Pi OS Lite) in place
of the desktop/recommended-software stages this appliance has no use for.

```sh
cp image/pi-gen-config.example image/pi-gen-config   # edit FIRST_USER_PASS
./image/build-image.sh                                # needs Docker running
```

This clones [pi-gen](https://github.com/RPi-Distro/pi-gen) (`bookworm-arm64`
branch) into `image/.pi-gen/` (gitignored), copies `stage-geiss4pi/` into it,
and runs `build-docker.sh`. Expect 30–90+ minutes under QEMU arm64 emulation
on a non-arm64 build host; the resulting image itself has zero emulation
overhead at runtime. Output lands in `image/.pi-gen/deploy/`.

`stage-geiss4pi/00-run.sh` clones the public repo straight into the image
(`/opt/geiss4pi-src`, HTTPS, no deploy key) and disables Wi-Fi at the
`config.txt` level (`dtoverlay=disable-wifi`) — the combo Wi-Fi/BT chip
shares an antenna, and this appliance only ever needs Ethernet, on demand,
for *Update From Repo*. `01-run-chroot.sh` creates the `geiss4pi` user,
builds the engine, and installs everything `install.sh` would on a live
system — except it only ever calls `systemctl enable`, never
`start`/`stop`/`restart` or `loginctl`, since the pi-gen build chroot has no
running systemd/D-Bus to talk to.

The image is built on bookworm, whose PipeWire (1.2) has no fixed-buffer setting, and
`upgrade-pipewire.sh` needs trixie: expect the
[small tugs](#troubleshooting-small-tugs-in-the-music) on it until the stage moves to
trixie. For now the manual install on Raspberry Pi OS trixie sounds better.

`ENABLE_SSH=1` in the example config is for debugging this internal image
during development; reconsider before treating this as anything beyond a
proof of concept.
