#!/bin/sh
# Appliance self-update: pull the public repo, rebuild, reinstall. Invoked
# from the on-screen menu's "Update From Repo" action (src/main.cpp) via the
# sudoers whitelist (image/geiss4pi-sudoers) -- no SSH, no typing beyond
# Enter. Usage on the appliance: plug Ethernet (DHCP, no configuration
# needed), open the menu, confirm, unplug once the engine restarts itself.
#
# Not meant for the manual dev workflow (`git pull && cmake --build &&
# sudo ./image/install.sh` from wherever you cloned the repo) -- this
# targets the fixed checkout path a provisioned image clones into.
set -eu

SRC=/opt/geiss4pi-src
LOG=/opt/geiss4pi/update.log

{
    echo "=== geiss4pi self-update: $(date) ==="
    # git and cmake run as the geiss4pi user: $SRC is owned by it, and git
    # refuses to operate on a repo it doesn't own when invoked as root
    # ("detected dubious ownership in repository").
    su geiss4pi -s /bin/sh -c "cd '$SRC' && git pull --ff-only"
    su geiss4pi -s /bin/sh -c "cmake --build '$SRC/build' -j\$(nproc)"
    "$SRC/image/install.sh"
    echo "=== geiss4pi self-update finished: $(date) ==="
} >>"$LOG" 2>&1
