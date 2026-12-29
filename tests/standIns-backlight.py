#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Fake PowerDevil brightness on the session bus, one built-in display
import dbus, dbus.service, sys
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

NAME, PATH = "org.kde.ScreenBrightness", "/org/kde/ScreenBrightness"
PROPERTIES = "org.freedesktop.DBus.Properties"


class Root(dbus.service.Object):
    @dbus.service.method(PROPERTIES, "s", "a{sv}")
    def GetAll(self, iface):
        return {"DisplaysDBusNames": dbus.Array(["display0"], "s")}


class Display(dbus.service.Object):
    value = 100

    @dbus.service.method(PROPERTIES, "s", "a{sv}")
    def GetAll(self, iface):
        return {"Label": "Built-in display", "IsInternal": True, "Brightness": dbus.Int32(self.value), "MaxBrightness": dbus.Int32(200)}

    @dbus.service.method(NAME + ".Display", "iu")
    def SetBrightness(self, value, flags):
        self.value = int(value)
        print("SetBrightness", self.value, int(flags), flush=True)


DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
claimed = dbus.service.BusName(NAME, bus)
objects = [Root(bus, PATH), Display(bus, PATH + "/display0")]
GLib.MainLoop().run()
