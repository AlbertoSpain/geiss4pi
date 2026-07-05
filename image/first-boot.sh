#!/bin/sh
# First-boot provisioning for the geiss4pi appliance image (docs/image-build.md).
# Idempotent: safe to re-run (skips steps already done via marker files).
set -e

MARKER=/var/lib/geiss4pi/.first-boot-done
mkdir -p /var/lib/geiss4pi
[ -f "$MARKER" ] && exit 0

# Restrict bluetoothd to A2DP Sink/AVRCP (media only), disabling HFP/HSP --
# see bluetooth-a2dp-only.conf for why (real Pi 3B testing showed failed
# Hands-Free negotiation attempts disrupting the A2DP media stream).
SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
if [ -f "$SCRIPT_DIR/bluetooth-a2dp-only.conf" ]; then
  mkdir -p /etc/systemd/system/bluetooth.service.d
  cp "$SCRIPT_DIR/bluetooth-a2dp-only.conf" /etc/systemd/system/bluetooth.service.d/override.conf
  systemctl daemon-reload || true
  systemctl restart bluetooth || true
fi

# Friendly, discoverable Bluetooth name so pairing from a phone is obvious.
if command -v bluetoothctl >/dev/null 2>&1; then
  HOSTNAME_SHORT=$(hostname -s)
  bluetoothctl system-alias "geiss4pi-${HOSTNAME_SHORT}" || true
  bluetoothctl discoverable-timeout 0 || true
  bluetoothctl power on || true
  bluetoothctl discoverable on || true
  bluetoothctl pairable on || true
fi

touch "$MARKER"
