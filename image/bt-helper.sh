#!/bin/sh
# bt-helper.sh -- thin bluetoothctl wrapper for the setup wizard's Pairing step.
#
# The wizard (GL UI, src/ui/Overlay.cpp) stays a pure front-end: all Bluetooth
# interaction lives here so it can be edited/tested over SSH without
# recompiling, and reused standalone for diagnostics:
#
#   bt-helper.sh discoverable-on    make the appliance visible & pairable
#   bt-helper.sh discoverable-off   stop advertising (wizard finished)
#   bt-helper.sh status             one line: "CONNECTED <device alias>" if an
#                                   audio source is connected, else
#                                   "WAITING <our bt name>"
#
# Pairing itself needs no interaction: the persistent NoInputNoOutput agent
# (bt-agent.py / geiss4pi-bt-agent.service) auto-accepts requests. This script
# only toggles visibility and reports state for the on-screen status line.
#
# Note: `bluetoothctl devices Connected` needs BlueZ >= 5.55 (Raspberry Pi OS
# Bullseye ships 5.55, Bookworm 5.66).

cmd="$1"
case "$cmd" in
  discoverable-on)
    bluetoothctl discoverable on >/dev/null 2>&1
    bluetoothctl pairable on >/dev/null 2>&1
    ;;
  discoverable-off)
    bluetoothctl discoverable off >/dev/null 2>&1
    ;;
  status)
    dev=$(bluetoothctl devices Connected 2>/dev/null | head -n1 | cut -d' ' -f3-)
    if [ -n "$dev" ]; then
      echo "CONNECTED $dev"
    else
      name=$(bluetoothctl show 2>/dev/null | sed -n 's/^[[:space:]]*Alias: //p' | head -n1)
      echo "WAITING ${name:-geiss4pi}"
    fi
    ;;
  *)
    echo "usage: $0 {discoverable-on|discoverable-off|status}" >&2
    exit 2
    ;;
esac
