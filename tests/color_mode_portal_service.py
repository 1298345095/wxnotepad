"""Private-session portal Settings contract; never run on an existing session bus."""

import json
import os
import sys
import time
from pathlib import Path

sys.path.append("/usr/lib/python3/dist-packages")
from gi.repository import Gio, GLib  # noqa: E402 -- Native GI is shared by the existing test environments.

PATH = "/org/freedesktop/portal/desktop"
IFACE = "org.freedesktop.portal.Settings"
NS = "org.freedesktop.appearance"
XML = """<node>
<interface name="org.freedesktop.portal.Settings">
<method name="Read"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
<method name="ReadOne"><arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/></method>
<method name="ReadAll"><arg type="as" direction="in"/><arg type="a{sa{sv}}" direction="out"/></method>
<signal name="SettingChanged"><arg type="s"/><arg type="s"/><arg type="v"/></signal>
<property name="version" type="u" access="read"/>
</interface>
<interface name="org.wxnotepad.PortalProbe">
<method name="Set"><arg type="u" direction="in"/></method>
</interface></node>"""

directory = Path(sys.argv[1])
assert os.environ.get("WXNOTEPAD_PRIVATE_PORTAL") == "1"
assert os.environ.get("DISPLAY") not in (None, ":0", ":0.0")
value = 2  # Portal contract: 0=no preference, 1=dark, 2=light.
bus = Gio.bus_get_sync(Gio.BusType.SESSION)
info = Gio.DBusNodeInfo.new_for_xml(XML)


def log(event, **fields):
    with (directory / "portal.jsonl").open("a", encoding="utf-8") as output:
        output.write(json.dumps(dict(monotonic=time.monotonic(), event=event, **fields)) + "\n")


def method(connection, sender, path, interface, name, params, invocation):
    global value
    args = params.unpack()
    log("method", sender=sender, interface=interface, method=name, args=args)
    if interface == "org.wxnotepad.PortalProbe" and name == "Set":
        value = args[0]
        assert value in (0, 1, 2)
        connection.emit_signal(
            None, PATH, IFACE, "SettingChanged", GLib.Variant("(ssv)", (NS, "color-scheme", GLib.Variant("u", value)))
        )
        connection.flush_sync(None)
        log("SettingChanged", value=value, signature="(ssv)")
        invocation.return_value(GLib.Variant("()", ()))
    elif name in ("Read", "ReadOne"):
        if args != (NS, "color-scheme"):
            invocation.return_dbus_error("org.freedesktop.portal.Error.NotFound", "Setting not found")
            return
        result = GLib.Variant("u", value)
        # Read's historical extra variant is explicit in the public portal API.
        if name == "Read":
            result = GLib.Variant("v", result)
        invocation.return_value(GLib.Variant("(v)", (result,)))
    elif name == "ReadAll":
        include = not args[0] or any(
            NS == pattern or pattern == "*" or (pattern.endswith("*") and NS.startswith(pattern[:-1]))
            for pattern in args[0]
        )
        result = {NS: {"color-scheme": GLib.Variant("u", value)}} if include else {}
        invocation.return_value(GLib.Variant("(a{sa{sv}})", (result,)))


for interface in info.interfaces:
    bus.register_object(PATH, interface, method, lambda *args: GLib.Variant("u", 2), None)


def acquired(connection, name):
    log("owned", name=name, pid=os.getpid())
    (directory / "ready").write_text(str(os.getpid()), encoding="ascii")


owner = Gio.bus_own_name_on_connection(
    bus, "org.freedesktop.portal.Desktop", Gio.BusNameOwnerFlags.DO_NOT_QUEUE, acquired, lambda *args: sys.exit(2)
)
GLib.MainLoop().run()
