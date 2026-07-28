# Appliance image scaffold

This directory holds the concrete artifacts referenced by
[docs/image-build.md](../docs/image-build.md): package list, systemd units, and
first-boot provisioning. **Status: scaffold, not yet wired into an actual
pi-gen build** -- see docs/roadmap.md Phase 6. What exists today lets you
provision a *manually installed* Raspberry Pi OS Lite system to boot straight
into geiss4pi; turning this into a one-command flashable image via
[pi-gen](https://github.com/RPi-Distro/pi-gen) is future work (needs Docker,
loop devices, and meaningful build time -- best done once the engine itself
has been validated on real hardware).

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

## Manual provisioning (today)

On a stock Raspberry Pi OS Lite (64-bit) with the engine already
built (see [docs/image-build.md](../docs/image-build.md#development-install)):

```sh
sudo xargs -a image/packages.txt apt install --no-install-recommends -y

sudo useradd -r -m -G render,input,audio,video geiss4pi || true
sudo mkdir -p /opt/geiss4pi
sudo cp build/geiss4pi image/first-boot.sh image/bt-agent.py image/bt-helper.sh /opt/geiss4pi/
sudo chmod +x /opt/geiss4pi/geiss4pi /opt/geiss4pi/first-boot.sh /opt/geiss4pi/bt-helper.sh
sudo cp -r presets /opt/geiss4pi/presets
sudo chown -R geiss4pi:geiss4pi /opt/geiss4pi

sudo mkdir -p /etc/wireplumber/wireplumber.conf.d
sudo cp image/wireplumber-bluez-headless.conf /etc/wireplumber/wireplumber.conf.d/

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

## Later: pi-gen stage

Phase 6 will add a `stage-geiss4pi/` pi-gen stage that automates exactly the
steps above (plus a custom boot splash and read-only rootfs option) into a
flashable `.img`, built via `pi-gen`'s Docker-based `build-docker.sh`.
