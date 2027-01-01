"""Exercise private display authentication through the real parallel CI entry point."""

import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CONCURRENT_SESSIONS = 40  # The overlapping X11/Wayland startup that reproduced the failure.
NATIVE_TOOLS = ("ctest", "Xvfb", "xauth", "xdpyinfo", "dbus-run-session", "xdotool", "xev", "setxkbmap", "xkbcomp")


@unittest.skipUnless(
    sys.platform == "linux" and all(shutil.which(tool) for tool in NATIVE_TOOLS),
    "Requires the native Linux GUI validation tools",
)
class PrivateXvfb(unittest.TestCase):
    def test_ctrl_alt_keypad_presses_reach_native_client_with_either_num_lock_state(self):
        probe = textwrap.dedent("""\
            import os, re, subprocess
            configured = subprocess.check_output(["xkbcomp", "-xkb", os.environ["DISPLAY"], "-"], text=True)
            mapping = subprocess.check_output(["setxkbmap", "-option", "", "-print"], text=True)
            original = subprocess.check_output(["xkbcomp", "-w", "0", "-xkb", "-", "-"], input=mapping, text=True)
            def other_keys(keymap):
                return re.sub(r"key\\s+<(KPAD|KPSU)>\\s*\\{[^}]*\\};", "", keymap)
            assert other_keys(configured) == other_keys(original), "non-keypad XKB types, symbols and actions changed"
            with subprocess.Popen(
                ["xev", "-event", "keyboard", "-name", "wxnotepad keypad probe"],
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
            ) as client:
                try:
                    window = subprocess.check_output(
                        ["xdotool", "search", "--sync", "--name", "^wxnotepad keypad probe$"],
                        text=True, timeout=3,
                    ).strip()
                    subprocess.run(["xdotool", "windowfocus", "--sync", window], check=True, timeout=3)
                    for num_lock in (False, True):
                        if num_lock:
                            subprocess.run(["xdotool", "key", "Num_Lock"], check=True, timeout=3)
                        for key in ("KP_Add", "KP_Subtract"):
                            subprocess.run(["xdotool", "key", "ctrl+alt+" + key], check=True, timeout=3)
                finally:
                    client.terminate()
                    output, _ = client.communicate(timeout=3)
            presses = []
            for event in output.split("KeyPress event,")[1:]:
                detail = re.search(
                    r"state (0x[0-9a-f]+), keycode \\d+ \\(keysym [^,]+, (KP_Add|KP_Subtract)\\)",
                    event.split("\\n\\n", 1)[0],
                )
                if detail:
                    presses.append((int(detail[1], 16), detail[2]))
            control_alt = 0xC
            num_lock_mask = 0x10
            assert presses == [
                (control_alt | lock, key)
                for lock in (0, num_lock_mask)
                for key in ("KP_Add", "KP_Subtract")
            ], output
            """)
        result = subprocess.run(
            [sys.executable, ROOT / "tools/runtime/xvfb_session.py", sys.executable, "-c", probe],
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=15,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_sequential_clients_connect_after_last_client_closes(self):
        probe = (
            "import ctypes\n"
            'x11=ctypes.CDLL("libX11.so.6")\n'
            "x11.XOpenDisplay.argtypes=[ctypes.c_char_p]\n"
            "x11.XOpenDisplay.restype=ctypes.c_void_p\n"
            "x11.XCloseDisplay.argtypes=[ctypes.c_void_p]\n"
            "for index in range(100):\n"
            "    display=x11.XOpenDisplay(None)\n"
            '    assert display, f"private display rejected sequential client {index}"\n'
            "    x11.XCloseDisplay(display)\n"
        )
        result = subprocess.run(
            [sys.executable, ROOT / "tools/runtime/xvfb_session.py", sys.executable, "-c", probe],
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=15,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_parallel_sessions_authenticate_and_keep_displays_independent(self):
        with tempfile.TemporaryDirectory(prefix="wxnotepad display sessions ") as temporary:
            directory = Path(temporary)
            probe = directory / "probe.py"
            probe.write_text(
                "import json,os,subprocess,sys,time\nfrom pathlib import Path\n"
                "root,index,count=sys.argv[1:]\nroot=Path(root)\n"
                'subprocess.run(["xdpyinfo"],check=True,stdout=subprocess.DEVNULL)\n'
                'data=Path(os.environ["XDG_DATA_HOME"])\n'
                "assert data.is_absolute() and data.is_dir(), data\n"
                '(root/(index+".json")).write_text(json.dumps(dict(display=os.environ["DISPLAY"],'
                'authority=os.environ["XAUTHORITY"],data=str(data))),encoding="utf-8")\n'
                "deadline=time.monotonic()+15\n"
                'while len(list(root.glob("*.json")))<int(count):\n'
                '    assert time.monotonic()<deadline, "private displays did not start concurrently"\n'
                "    time.sleep(.01)\n",
                encoding="utf-8",
            )
            results = directory / "results"
            results.mkdir()
            definitions = []
            for index in range(CONCURRENT_SESSIONS):
                arguments = " ".join(
                    f"[==[{value}]==]" for value in (sys.executable, probe, results, index, CONCURRENT_SESSIONS)
                )
                definitions.append(f"add_test(display_{index} {arguments})")
            (directory / "CTestTestfile.cmake").write_text("\n".join(definitions), encoding="utf-8")
            command = [
                sys.executable,
                "-X",
                "utf8",
                ROOT / ".github/scripts/ci.py",
                "test",
                "--backend",
                "x11",
                "--cmake-dir",
                directory,
                "--jobs",
                str(CONCURRENT_SESSIONS),
                "--report-dir",
                directory / "reports",
            ]
            with subprocess.Popen(
                command,
                env=dict(os.environ, XDG_DATA_HOME=str(directory)),
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                encoding="utf-8",
                start_new_session=True,
            ) as process:
                try:
                    output, _ = process.communicate(timeout=60)
                except subprocess.TimeoutExpired:
                    os.killpg(process.pid, signal.SIGKILL)
                    output, _ = process.communicate()
                    self.fail("Private display sessions exceeded their 60-second deadline:\n" + output)
            self.assertEqual(process.returncode, 0, output)
            observations = [json.loads(path.read_text(encoding="utf-8")) for path in results.glob("*.json")]
            self.assertEqual(len(observations), CONCURRENT_SESSIONS)
            self.assertEqual(len({item["display"] for item in observations}), CONCURRENT_SESSIONS)
            self.assertEqual(len({item["authority"] for item in observations}), CONCURRENT_SESSIONS)
            self.assertEqual(len({item["data"] for item in observations}), CONCURRENT_SESSIONS)
            self.assertTrue(all(not Path(item["data"]).exists() for item in observations))
            self.assertTrue(
                all(not Path(item["authority"]).exists() for item in observations),
                "private authentication files are removed after their command exits",
            )

    def test_failed_child_keeps_status_and_removes_private_authority(self):
        result = subprocess.run(
            [
                sys.executable,
                ROOT / "tools/runtime/xvfb_session.py",
                sys.executable,
                "-c",
                'import os,sys; print(os.environ["XAUTHORITY"]); sys.exit(23)',
            ],
            capture_output=True,
            text=True,
            encoding="utf-8",
            timeout=15,
        )
        self.assertEqual(result.returncode, 23, result.stdout + result.stderr)
        self.assertFalse(Path(result.stdout.strip()).exists())


if __name__ == "__main__":
    unittest.main()
