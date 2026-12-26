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
DONE_COMMIT=/opt/geiss4pi/updated-commit  # last one this script fully installed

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

# Shown next to the menu item (src/main.cpp, UpdateStatus).
STAGE=start
status() { echo "$1" > /run/geiss4pi-update-status; }
stage() { STAGE=$1; status "$1"; }

# Whatever fails, say so and never leave the visualizer stopped (starting it is
# a no-op if it's running).
trap '[ $? = 0 ] || status "failed $STAGE"; systemctl start geiss4pi.service' EXIT

{
    echo "=== geiss4pi self-update: $(date) ==="
    # git and cmake run as the checkout's owner, not root: git refuses to
    # operate on a repo owned by another uid ("detected dubious ownership in
    # repository"), and build artifacts should stay owned by that user.
    OWNER=$(stat -c %U "$SRC")
    stage download
    su "$OWNER" -s /bin/sh -c "cd '$SRC' && GIT_TERMINAL_PROMPT=0 git pull --ff-only"
    HEAD=$(su "$OWNER" -s /bin/sh -c "git -C '$SRC' rev-parse HEAD")
    if [ "$HEAD" = "$(cat "$DONE_COMMIT" 2>/dev/null || true)" ]; then
        echo "Already up to date ($HEAD)"
        status current
        exit 0
    fi
    stage build
    # -j2, not nproc: a compiler process peaks at ~330 MB, and four of them don't
    # fit in the Pi 3B+'s 1 GB next to the running visualizer and audio stack.
    su "$OWNER" -s /bin/sh -c "cmake --build '$SRC/build' -j2"
    stage install
    "$SRC/image/install.sh"
    echo "$HEAD" > "$DONE_COMMIT"
    status done
    echo "=== geiss4pi self-update finished: $(date) ==="
    if [ -e "$REBOOT_FLAG" ]; then
        echo "Audio config changed -- rebooting to apply it"
        systemctl reboot
    fi
} >>"$LOG" 2>&1
