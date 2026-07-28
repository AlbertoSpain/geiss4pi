#!/usr/bin/env python3
"""Persistent BlueZ pairing agent for the geiss4pi appliance.

Registers an auto-accepting org.bluez.Agent1 with DisplayYesNo capability:
pairing negotiates *numeric comparison*, so the phone shows a 6-digit
confirmation code and asks its user to confirm, while this agent
auto-confirms the Pi's side (RequestConfirmation returns immediately).
Someone has to answer those D-Bus requests or BlueZ just fails the
handshake.

Earlier versions used NoInputNoOutput ("just works": no code anywhere),
but real-phone testing against a Pi 3B+ found phones happily pairing via
the code-confirmation flow while giving an unexplained "incorrect PIN"
error otherwise -- DisplayYesNo matches what phones expect from an audio
device and gives their user a visible confirm step, at the same effective
trust level (the Pi side auto-confirms either way).

Why this exists: `bluetoothctl`'s interactive "agent on" only registers an
agent for the lifetime of that shell session. Once you close it, BlueZ has
no agent to ask, and every subsequent pairing/reconnection request that
needs *any* confirmation fails with "No agent available for request type N"
in the logs -- this was observed on real Pi 3B hardware and looked like
random Bluetooth disconnects. This script runs permanently as a systemd
service (geiss4pi-bt-agent.service) instead.

Modeled on BlueZ's own test/simple-agent example, trimmed to auto-accept.
"""
import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

AGENT_INTERFACE = "org.bluez.Agent1"
AGENT_PATH = "/geiss4pi/agent"


class Agent(dbus.service.Object):
    @dbus.service.method(AGENT_INTERFACE, in_signature="", out_signature="")
    def Release(self):
        pass

    @dbus.service.method(AGENT_INTERFACE, in_signature="os", out_signature="")
    def AuthorizeService(self, device, uuid):
        return

    @dbus.service.method(AGENT_INTERFACE, in_signature="o", out_signature="s")
    def RequestPinCode(self, device):
        return "0000"

    @dbus.service.method(AGENT_INTERFACE, in_signature="o", out_signature="u")
    def RequestPasskey(self, device):
        return dbus.UInt32(0)

    @dbus.service.method(AGENT_INTERFACE, in_signature="ou", out_signature="")
    def DisplayPasskey(self, device, passkey):
        pass

    @dbus.service.method(AGENT_INTERFACE, in_signature="os", out_signature="")
    def DisplayPinCode(self, device, pincode):
        pass

    @dbus.service.method(AGENT_INTERFACE, in_signature="ou", out_signature="")
    def RequestConfirmation(self, device, passkey):
        return  # auto-confirm, no prompt possible on a headless appliance

    @dbus.service.method(AGENT_INTERFACE, in_signature="o", out_signature="")
    def RequestAuthorization(self, device):
        return

    @dbus.service.method(AGENT_INTERFACE, in_signature="", out_signature="")
    def Cancel(self):
        pass


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    Agent(bus, AGENT_PATH)
    manager = dbus.Interface(bus.get_object("org.bluez", "/org/bluez"), "org.bluez.AgentManager1")
    manager.RegisterAgent(AGENT_PATH, "DisplayYesNo")
    manager.RequestDefaultAgent(AGENT_PATH)
    print("geiss4pi bt-agent: registered DisplayYesNo agent, auto-confirming pairing", flush=True)
    GLib.MainLoop().run()


if __name__ == "__main__":
    main()
