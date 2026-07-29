#!/bin/sh
# Appliance self-update: pull the repo, rebuild, reinstall. Invoked from the
# on-screen menu's "Update From Repo" action (src/main.cpp) via the sudoers
# whitelist (image/geiss4pi-sudoers) -- no SSH, no typing beyond Enter.
# Usage on the appliance: plug Ethernet (DHCP, no configuration needed), open
# the menu, confirm, unplug once the engine restarts itself.
#
# Works against whichever checkout the running install came from: install.sh
# records its own repo path in /opt/geiss4pi/src-path (a manual dev checkout
# at any path, or the pi-gen image's /opt/geiss4pi-src -- the fallback here,
# for images provisioned before their first self-update).
set -eu

SRC=$(cat /opt/geiss4pi/src-path 2>/dev/null || echo /opt/geiss4pi-src)
LOG=/opt/geiss4pi/update.log

{
    echo "=== geiss4pi self-update: $(date) ==="
    # git and cmake run as the checkout's owner, not root: git refuses to
    # operate on a repo owned by another uid ("detected dubious ownership in
    # repository"), and build artifacts should stay owned by that user.
    OWNER=$(stat -c %U "$SRC")
    su "$OWNER" -s /bin/sh -c "cd '$SRC' && git pull --ff-only"
    su "$OWNER" -s /bin/sh -c "cmake --build '$SRC/build' -j\$(nproc)"
    "$SRC/image/install.sh"
    echo "=== geiss4pi self-update finished: $(date) ==="
} >>"$LOG" 2>&1
