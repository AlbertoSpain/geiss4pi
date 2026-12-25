#!/bin/bash -e
# Runs INSIDE the target rootfs chroot, transparently emulated via QEMU
# user-mode (binfmt_misc) when the build host isn't arm64 -- pi-gen's
# `on_chroot` helper handles the mount/chroot mechanics. This is where the
# geiss4pi binary gets compiled: `cmake --build` here produces a genuine
# arm64 executable, just slower to run than on real hardware.
#
# Deliberately NOT a verbatim reuse of image/install.sh: that script calls
# `systemctl stop/restart` and `loginctl enable-linger`, both of which talk
# to a running systemd/logind that does not exist inside a chroot during
# image build. This mirrors install.sh's file-copy steps (kept in the same
# order, same file list) but only ever calls `systemctl enable` -- the
# services start for real the first time the image actually boots. If you
# change what install.sh installs, mirror the change here too.

on_chroot << 'EOF'
id geiss4pi >/dev/null 2>&1 || useradd -r -m -G render,input,audio,video geiss4pi

# Linger, without a running logind to ask: this marker file is exactly what
# `loginctl enable-linger` creates (stable, documented systemd-logind
# behavior) -- the geiss4pi user's PipeWire/WirePlumber session must come up
# with nobody logged in, or the engine's capture stream can't connect.
mkdir -p /var/lib/systemd/linger
touch /var/lib/systemd/linger/geiss4pi

cd /opt/geiss4pi-src
su geiss4pi -c "cmake -B build -DGEISS4PI_PLATFORM=SDL"
su geiss4pi -c "cmake --build build -j\$(nproc)"

install -d /opt/geiss4pi
install -m 0755 build/geiss4pi image/first-boot.sh image/bt-helper.sh image/self-update.sh /opt/geiss4pi/
install -m 0644 image/bt-agent.py /opt/geiss4pi/
printf '%s\n' /opt/geiss4pi-src > /opt/geiss4pi/src-path
cp -r presets /opt/geiss4pi/presets
chown -R geiss4pi:geiss4pi /opt/geiss4pi /opt/geiss4pi-src

install -d /etc/wireplumber/wireplumber.conf.d /etc/pipewire/pipewire.conf.d
install -m 0644 image/wireplumber-bluez-headless.conf image/wireplumber-alsa-headroom.conf \
                /etc/wireplumber/wireplumber.conf.d/
install -m 0644 image/pipewire-appliance.conf /etc/pipewire/pipewire.conf.d/

install -m 0644 image/security-limits-audio.conf /etc/security/limits.d/geiss4pi-audio.conf

for svc in pipewire pipewire-pulse wireplumber; do
    install -d "/etc/systemd/user/$svc.service.d"
    install -m 0644 image/systemd-user-rt-limits.conf "/etc/systemd/user/$svc.service.d/99-geiss4pi-rt.conf"
done
for unit in pipewire.service pipewire.socket pipewire-pulse.service \
            pipewire-pulse.socket wireplumber.service; do
    install -d "/etc/systemd/user/$unit.d"
    install -m 0644 image/systemd-user-audio-appliance-only.conf \
                    "/etc/systemd/user/$unit.d/99-geiss4pi-appliance-only.conf"
done

install -m 0440 image/geiss4pi-sudoers /etc/sudoers.d/geiss4pi

install -m 0644 image/geiss4pi.service image/geiss4pi-first-boot.service \
                image/geiss4pi-bt-agent.service /etc/systemd/system/
systemctl enable geiss4pi-first-boot.service geiss4pi-bt-agent.service geiss4pi.service

# The visualizer owns the screen from boot; a getty prompting for a login
# underneath it serves no purpose on an appliance with no keyboard attached.
systemctl disable getty@tty1.service
EOF
