#!/bin/bash -e
# Runs on the HOST (not chrooted) -- see pi-gen's README for the distinction.
# Clones the public repo into the target rootfs and patches the boot
# partition's text files. Both are plain file operations, no target-arch
# execution involved, so there is no reason to pay the QEMU-emulation cost
# of a chroot for them (that's reserved for 01-run-chroot.sh's actual build).

# Shallow, HTTPS (no deploy key needed -- this is also what the appliance's
# own self-update pulls from later, image/self-update.sh).
git clone --depth 1 https://github.com/AlbertoSpain/geiss4pi.git \
    "${ROOTFS_DIR}/opt/geiss4pi-src"

CONFIG_TXT="${ROOTFS_DIR}/boot/firmware/config.txt"
CMDLINE_TXT="${ROOTFS_DIR}/boot/firmware/cmdline.txt"

# gpu_mem: the engine needs headroom beyond the default split for its
# feedback FBOs (docs/image-build.md). dtoverlay=vc4-kms-v3d is already the
# stock default (grep to confirm rather than duplicate it -- fail loudly if
# a future pi-gen base image ever stops shipping it by default).
grep -q '^dtoverlay=vc4-kms-v3d' "$CONFIG_TXT" || {
    echo "stage-geiss4pi: expected 'dtoverlay=vc4-kms-v3d' already in config.txt" >&2
    exit 1
}
{
    echo ""
    echo "# geiss4pi appliance overrides (image/stage-geiss4pi/00-run.sh)"
    echo "gpu_mem=128"
    # The combo Wi-Fi/Bluetooth chip (BCM43438) shares one radio/antenna;
    # rendering under Bluetooth A2DP load showed measurably fewer audio
    # microcuts with Wi-Fi off (docs/image-build.md#troubleshooting). The
    # appliance only ever needs RJ45 (first boot + on-demand "Update From
    # Repo"), so the radio is never missed. Remove this line to get Wi-Fi
    # back if a given Pi has no Ethernet available.
    echo "dtoverlay=disable-wifi"
} >> "$CONFIG_TXT"

# Quiet boot: the engine takes the screen over via DRM/KMS within a few
# seconds of multi-user.target (docs/image-build.md#boot-experience); kernel
# log spam and the rainbow splash have nothing useful to show on an
# appliance with no keyboard attached.
#
# video=: force 720p unconditionally rather than depend on boot-time EDID; at
# 1080p, scanout and the present pass take ~2.3x the SDRAM bandwidth from the
# audio chain (image/README.md#troubleshooting). It is a kernel parameter:
# config.txt silently ignores it, so it must go here.
sed -i 's/$/ quiet loglevel=0 logo.nologo video=HDMI-A-1:1280x720@60D/' "$CMDLINE_TXT"
