#!/bin/sh
# Appliance self-update: pull the repo, rebuild, reinstall. Invoked from the
# on-screen menu's "Update From Repo" action (src/main.cpp) via the sudoers
# whitelist (image/geiss4pi-sudoers) -- no SSH, no typing beyond Enter.
# Usage on the appliance: plug Ethernet (DHCP, no configuration needed), open
# the menu, confirm, unplug once the engine restarts itself (or the whole Pi
# reboots, when the update touched the audio-stack config).
#
# Works against whichever checkout the running install came from: install.sh
# records its own repo path in /opt/geiss4pi/src-path (a manual dev checkout
# at any path, or the pi-gen image's /opt/geiss4pi-src -- the fallback here,
# for images provisioned before their first self-update).
set -eu

SRC=$(cat /opt/geiss4pi/src-path 2>/dev/null || echo /opt/geiss4pi-src)
LOG=/opt/geiss4pi/update.log
REBOOT_FLAG=/run/geiss4pi-reboot-required # written by install.sh

# Launched from the menu we live in geiss4pi.service's cgroup, and install.sh
# stops that service to swap the binary -- systemd would kill this script along
# with it, leaving the old version installed and the screen dead. Continue in a
# transient unit of our own. The fixed unit name also makes a second menu press
# fail harmlessly while an update is running, and the low priority keeps the
# compile out of the way of the music.
if [ -z "${GEISS4PI_UPDATE_DETACHED:-}" ]; then
    exec systemd-run --quiet --collect --unit=geiss4pi-self-update \
        --setenv=GEISS4PI_UPDATE_DETACHED=1 \
        --property=Nice=15 --property=IOSchedulingClass=idle "$0"
fi

# Whatever fails, never leave the visualizer stopped (no-op if it's running).
trap 'systemctl start geiss4pi.service' EXIT

{
    echo "=== geiss4pi self-update: $(date) ==="
    # git and cmake run as the checkout's owner, not root: git refuses to
    # operate on a repo owned by another uid ("detected dubious ownership in
    # repository"), and build artifacts should stay owned by that user.
    OWNER=$(stat -c %U "$SRC")
    su "$OWNER" -s /bin/sh -c "cd '$SRC' && git pull --ff-only"
    # -j2, not nproc: a compiler process peaks at ~330 MB, and four of them don't
    # fit in the Pi 3B+'s 1 GB next to the running visualizer and audio stack.
    su "$OWNER" -s /bin/sh -c "cmake --build '$SRC/build' -j2"
    "$SRC/image/install.sh"
    echo "=== geiss4pi self-update finished: $(date) ==="
    if [ -e "$REBOOT_FLAG" ]; then
        echo "Audio config changed -- rebooting to apply it"
        systemctl reboot
    fi
} >>"$LOG" 2>&1
