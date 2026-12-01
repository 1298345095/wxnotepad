"""Use an owned D-Bus policy to reject real item registration at a real KDE tray."""

import os
import select
import subprocess
import sys
import tempfile
from pathlib import Path
from xml.sax.saxutils import escape


def main():
    with tempfile.TemporaryDirectory(prefix="wxnotepad-tray-rejected-") as temporary:
        root = Path(temporary)
        configuration = root / "bus.conf"
        configuration.write_text(
            '<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" '
            '"http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">'
            "<busconfig><type>session</type><listen>unix:tmpdir=" + escape(str(root)) + "</listen>"
            '<auth>EXTERNAL</auth><policy context="default"><allow user="*"/><allow own="*"/>'
            '<allow send_destination="*"/><allow receive_sender="*"/>'
            '<deny send_interface="org.kde.StatusNotifierWatcher" send_member="RegisterStatusNotifierItem"/>'
            "</policy></busconfig>",
            encoding="utf-8",
        )
        with (root / "dbus.log").open("w+", encoding="utf-8") as log:
            bus = subprocess.Popen(
                ["dbus-daemon", "--nofork", "--print-address=1", "--config-file", str(configuration)],
                stdout=subprocess.PIPE,
                stderr=log,
                text=True,
            )
            try:
                if not select.select([bus.stdout], [], [], 3)[0]:
                    raise RuntimeError("Owned publication-rejection session bus did not start")
                address = bus.stdout.readline().strip()
                if not address or bus.poll() is not None:
                    raise RuntimeError("Owned publication-rejection bus has no usable address")
                env = dict(os.environ, DBUS_SESSION_BUS_ADDRESS=address)
                return subprocess.call(sys.argv[1:], env=env)
            finally:
                if bus.poll() is None:
                    bus.terminate()
                try:
                    bus.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    bus.kill()
                    bus.wait(timeout=3)
                bus.stdout.close()
                log.seek(0)
                print(log.read(), end="")


if __name__ == "__main__":
    sys.exit(main())
