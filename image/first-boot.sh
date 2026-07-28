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
#
# The bluetoothd binary path varies across distros/bluez versions -- a
# hardcoded path in the drop-in caused systemd exit 203 (exec failed) on real
# Pi OS. Detect it at runtime instead and only install the override if found,
# so a wrong guess can never crash-loop bluetooth.service.
BLUETOOTHD_BIN=$(command -v bluetoothd 2>/dev/null || true)
if [ -z "$BLUETOOTHD_BIN" ]; then
  for candidate in /usr/lib/bluetooth/bluetoothd /usr/libexec/bluetooth/bluetoothd \
                   /usr/sbin/bluetoothd /usr/local/lib/bluetooth/bluetoothd; do
    if [ -x "$candidate" ]; then
      BLUETOOTHD_BIN="$candidate"
      break
    fi
  done
fi
if [ -n "$BLUETOOTHD_BIN" ]; then
  mkdir -p /etc/systemd/system/bluetooth.service.d
  cat > /etc/systemd/system/bluetooth.service.d/override.conf <<EOF
[Service]
ExecStart=
ExecStart=$BLUETOOTHD_BIN --noplugin=hfp_hf,hfp_ag,hsp_hs,hsp_ag
EOF
  systemctl daemon-reload || true
  systemctl restart bluetooth || true
else
  echo "geiss4pi first-boot: bluetoothd binary not found in any known location;" >&2
  echo "  skipping A2DP-only override (see image/bluetooth-a2dp-only.conf)" >&2
fi

# The adapter can start rfkill-soft-blocked (seen on a real Pi 3B+: the
# block persists across reboots via systemd-rfkill, leaving Powered: no and
# every discoverable/pair attempt failing silently). Unblock once, as root.
command -v rfkill >/dev/null 2>&1 && rfkill unblock bluetooth || true

# Friendly Bluetooth name, plus initial visibility so pairing works even
# before the setup wizard first runs. This is only the pre-wizard state:
# the wizard's Pairing step owns discoverability from then on (re-asserted
# every 2s via bt-helper.sh, switched off when the wizard completes), so no
# permanent discoverable-timeout is set here.
if command -v bluetoothctl >/dev/null 2>&1; then
  HOSTNAME_SHORT=$(hostname -s)
  bluetoothctl system-alias "geiss4pi-${HOSTNAME_SHORT}" || true
  bluetoothctl power on || true
  bluetoothctl discoverable on || true
  bluetoothctl pairable on || true
fi

touch "$MARKER"
