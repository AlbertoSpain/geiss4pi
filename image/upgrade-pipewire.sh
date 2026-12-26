#!/bin/sh
# One-off, reversible upgrade of the audio stack to PipeWire 1.6 from Debian
# backports. Run once per install; separate from install.sh (and from the menu's
# update) because it replaces system packages.
#
#   sudo ./image/upgrade-pipewire.sh            # upgrade, then reboot
#   sudo ./image/upgrade-pipewire.sh --revert   # back to the stock version
#
# Why: Raspberry Pi OS trixie ships 1.4.2, whose Bluetooth receive buffer can't
# be sized by hand. Left automatic it speeds playback up (as much as 0.5%) to
# shrink itself, runs with almost no margin, empties on the next radio hiccup
# and refills -- heard as occasional small tugs in the music, regardless of
# render load. 1.6 adds bluez5.decode-buffer.latency, which
# wireplumber-bluez-headless.conf sets (1.4.2 ignores it).
# The stock package's own patches only touch libcamera; nothing audio is lost.
set -eu

LIST=/etc/apt/sources.list.d/geiss4pi-backports.sources
KEYRING=/usr/share/keyrings/debian-archive-keyring.gpg
export DEBIAN_FRONTEND=noninteractive

[ "$(id -u)" = 0 ] || { echo "error: run as root: sudo $0" >&2; exit 1; }
. /etc/os-release
[ "${VERSION_CODENAME:-}" = trixie ] || {
    echo "error: needs Raspberry Pi OS / Debian trixie, this is '${VERSION_CODENAME:-unknown}'" >&2
    exit 1
}

# Every installed package built from these two sources must move together.
PKGS=$(dpkg-query -W -f '${db:Status-Abbrev} ${source:Package} ${Package}\n' |
    awk '$1 == "ii" && ($2 == "pipewire" || $2 == "wireplumber") { print $3 }')
[ -n "$PKGS" ] || { echo "error: PipeWire is not installed" >&2; exit 1; }

case "${1:-}" in
"")
    [ -e "$KEYRING" ] || { echo "error: $KEYRING missing (package debian-archive-keyring)" >&2; exit 1; }
    cat > "$LIST" <<SOURCES
Types: deb
URIs: http://deb.debian.org/debian
Suites: trixie-backports
Components: main
Signed-By: $KEYRING
SOURCES
    apt-get update
    # shellcheck disable=SC2086
    apt-get install -y --no-remove --no-install-recommends -t trixie-backports $PKGS
    ;;
--revert)
    rm -f "$LIST"
    apt-get update
    # With backports gone, the first version madison lists is the stock one.
    TARGETS=""
    for p in $PKGS; do
        v=$(apt-cache madison "$p" | awk -F' *[|] *' 'NR == 1 { print $2 }')
        [ -n "$v" ] || { echo "error: no stock version of $p found" >&2; exit 1; }
        TARGETS="$TARGETS $p=$v"
    done
    # shellcheck disable=SC2086
    apt-get install -y --no-remove --no-install-recommends --allow-downgrades $TARGETS
    ;;
*)
    echo "usage: $0 [--revert]" >&2
    exit 2
    ;;
esac

echo "PipeWire is now $(dpkg-query -W -f '${Version}' pipewire). REBOOT to apply: sudo reboot"
