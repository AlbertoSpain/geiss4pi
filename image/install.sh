#!/bin/sh
# Idempotent install/update of the geiss4pi appliance from a git checkout.
# Run from anywhere, after building:
#   cd ~/geiss4pi && git pull && cmake --build build -j2 && sudo ./image/install.sh
#
# Safe to re-run after every pull: copies binary + presets + helper scripts to
# /opt/geiss4pi, installs the systemd units, the PipeWire/WirePlumber drop-ins
# and the sudoers whitelist, restarts the service, and says when a reboot is
# needed (audio-stack drop-ins changed -- they load with the boot-time
# PipeWire session). This is the exact step list from image/README.md, kept in
# sync with it; the pi-gen stage (docs/roadmap.md Phase 6) will reuse it.
set -eu

REPO="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
BIN="$REPO/build/geiss4pi"
[ -x "$BIN" ] || { echo "error: $BIN not found -- build first: cmake --build build -j2" >&2; exit 1; }
[ "$(id -u)" = 0 ] || { echo "error: run as root: sudo ./image/install.sh" >&2; exit 1; }

id geiss4pi >/dev/null 2>&1 || useradd -r -m -G render,input,audio,video geiss4pi
# The geiss4pi user's PipeWire/WirePlumber session must run with nobody logged
# in: linger starts user@<uid> at boot. Without it the engine's capture cannot
# connect (pw_stream_connect -112) and the ALSA/Bluetooth devices get grabbed
# by whichever interactive session comes up instead. Idempotent.
loginctl enable-linger geiss4pi

# Audio-stack drop-ins only take effect on the next boot's PipeWire session;
# detect changes before overwriting so we can say so at the end.
NEED_REBOOT=0
for f in wireplumber-bluez-headless.conf wireplumber-alsa-headroom.conf; do
    cmp -s "$REPO/image/$f" "/etc/wireplumber/wireplumber.conf.d/$f" || NEED_REBOOT=1
done
cmp -s "$REPO/image/pipewire-appliance.conf" \
       "/etc/pipewire/pipewire.conf.d/pipewire-appliance.conf" || NEED_REBOOT=1

# Stop before swapping the binary (cp onto a running executable fails with
# ETXTBSY); restarted below.
systemctl stop geiss4pi.service 2>/dev/null || true

install -d /opt/geiss4pi
install -m 0755 "$BIN" "$REPO/image/first-boot.sh" "$REPO/image/bt-helper.sh" \
                "$REPO/image/self-update.sh" /opt/geiss4pi/
install -m 0644 "$REPO/image/bt-agent.py" /opt/geiss4pi/
# Record which checkout this install came from, so the menu's "Update From
# Repo" (self-update.sh) updates the same one -- a manual dev checkout at any
# path works just like the pi-gen image's /opt/geiss4pi-src.
printf '%s\n' "$REPO" > /opt/geiss4pi/src-path
rm -rf /opt/geiss4pi/presets
cp -r "$REPO/presets" /opt/geiss4pi/presets
chown -R geiss4pi:geiss4pi /opt/geiss4pi

install -d /etc/wireplumber/wireplumber.conf.d /etc/pipewire/pipewire.conf.d
install -m 0644 "$REPO/image/wireplumber-bluez-headless.conf" \
                "$REPO/image/wireplumber-alsa-headroom.conf" /etc/wireplumber/wireplumber.conf.d/
install -m 0644 "$REPO/image/pipewire-appliance.conf" /etc/pipewire/pipewire.conf.d/

# PAM hard caps that make the per-unit RT rlimits below applicable at all
# (an unprivileged user manager cannot exceed its own hard limits -- see the
# file's comments); takes effect on the next boot's user session.
cmp -s "$REPO/image/security-limits-audio.conf" \
       /etc/security/limits.d/geiss4pi-audio.conf || NEED_REBOOT=1
install -m 0644 "$REPO/image/security-limits-audio.conf" /etc/security/limits.d/geiss4pi-audio.conf

# Realtime rlimits for the audio stack's user services (see the file's
# comments); takes effect on the next boot's PipeWire session.
for svc in pipewire pipewire-pulse wireplumber; do
    cmp -s "$REPO/image/systemd-user-rt-limits.conf" \
           "/etc/systemd/user/$svc.service.d/99-geiss4pi-rt.conf" || NEED_REBOOT=1
    install -d "/etc/systemd/user/$svc.service.d"
    install -m 0644 "$REPO/image/systemd-user-rt-limits.conf" \
                    "/etc/systemd/user/$svc.service.d/99-geiss4pi-rt.conf"
done
# Exactly one audio session may own the devices: block PipeWire/WirePlumber
# for every user except geiss4pi (see the file's comments -- an interactive
# SSH/console login would socket-activate a competing stack, which fights
# over the ALSA devices and the BlueZ media registration and audibly cuts
# the A2DP stream).
for unit in pipewire.service pipewire.socket pipewire-pulse.service \
            pipewire-pulse.socket wireplumber.service; do
    cmp -s "$REPO/image/systemd-user-audio-appliance-only.conf" \
           "/etc/systemd/user/$unit.d/99-geiss4pi-appliance-only.conf" || NEED_REBOOT=1
    install -d "/etc/systemd/user/$unit.d"
    install -m 0644 "$REPO/image/systemd-user-audio-appliance-only.conf" \
                    "/etc/systemd/user/$unit.d/99-geiss4pi-appliance-only.conf"
done

# Tells self-update.sh to reboot; cleared by the reboot itself (/run is tmpfs).
# Set as soon as it's known: a re-run after a failure below would find the
# drop-ins already in place and no longer see a change.
[ "$NEED_REBOOT" = 0 ] || touch /run/geiss4pi-reboot-required

install -m 0440 "$REPO/image/geiss4pi-sudoers" /etc/sudoers.d/geiss4pi

install -m 0644 "$REPO/image/geiss4pi.service" "$REPO/image/geiss4pi-first-boot.service" \
                "$REPO/image/geiss4pi-bt-agent.service" /etc/systemd/system/
systemctl daemon-reload
systemctl enable geiss4pi-first-boot.service geiss4pi-bt-agent.service geiss4pi.service >/dev/null 2>&1
systemctl restart geiss4pi-bt-agent.service || echo "warning: Bluetooth pairing agent failed to start" >&2
systemctl start geiss4pi.service

if [ "$NEED_REBOOT" = 1 ]; then
    echo "geiss4pi updated. Audio drop-ins changed -- REBOOT to apply them: sudo reboot"
else
    echo "geiss4pi updated and restarted."
fi
