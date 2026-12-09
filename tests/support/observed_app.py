"""Drive an editor process through its file observation protocol."""

import ctypes
import json
import os
import shutil
import signal
import subprocess
import sys
import time
from ctypes import wintypes
from pathlib import Path

from resource_process import command, observation_context, wait_state
from support.app_package import menus


class Application:
    def __init__(self, executable, folder, environment, startup=None):
        self.folder = folder
        self.sequence = 0
        (folder / "state").unlink(missing_ok=True)
        arguments = [str(executable), "--observe", str(folder)]
        if startup is not None:
            arguments += ["--startup-file", str(startup)]
        self.process = subprocess.Popen(arguments, env=environment, stderr=sys.stderr)
        self.state = wait_state(folder, self.process, lambda s: s["sequence"] == "0")

    def begin(self, operation, source=""):
        self.sequence += 1
        command(self.folder, f"{self.sequence}\n{operation}\n{source}\n")

    def finish(self):
        self.state = wait_state(self.folder, self.process, lambda state: state["sequence"] == str(self.sequence))
        assert self.state["result"] == "ok", self.state
        return self.state

    def send(self, operation, source=""):
        self.begin(operation, source)
        return self.finish()

    def choose(self, identity):
        return self.send("menu", str(identity))

    def menu(self, item, menu=None):
        if menu is None:
            menu = (
                "Settings"
                if item
                in {
                    "Auto Indent",
                    "Auto-Shrink Horizontal Scrollbar",
                    "Insert Tabs as Spaces",
                    "Tab Settings...",
                    "Long Line Settings...",
                    "Save Settings On Exit",
                    "Save Settings Now",
                    "Remember Search Options",
                }
                else "View"
            )
        self.named_menu(menu, item)

    def named_menu(self, menu, item):
        self.send("menu", f"{menu}\t{item}")

    def snapshot(self):
        return self.send("snapshot")

    def scheme(self, name, dialogs=None):
        """Select through an original quick menu or the real F12 chooser."""
        captions = {
            "Plain Text": "Text File",
            "Bash": "Shell Script",
            "m4": "M4 Macro",
            "SVG": "SVG Document",
            "XSLT": "XSLT Stylesheet",
            "DTD": "XML DTD",
            "JSP": "JSP Page",
            "JSPX": "JSP XML",
            "ASP VBScript": "ASP (VBScript)",
            "ASP JavaScript": "ASP (JScript)",
            "ASP.NET C#": "ASP.NET (C#)",
            "ASP.NET VB": "ASP.NET (VB.NET)",
        }
        caption = captions.get(name, name)
        choices = menus(self.state)
        paths = [item["path"] for item in choices.values()]
        quick = [
            identity
            for identity, item in choices.items()
            if item["path"].startswith("4/")
            and item["label"].split("\t", 1)[0].replace("&", "") == caption
            and not any(path.startswith(item["path"] + "/") for path in paths)
        ]
        if quick:
            assert len(quick) == 1 and choices[quick[0]]["enabled"] == "1", quick
            self.choose(quick[0])
            assert menus(self.state)[quick[0]]["checked"] == "1", self.state
            return
        if dialogs is None:
            from localization_native import Dialogs

            if not hasattr(self, "scheme_dialogs"):
                self.scheme_dialogs = Dialogs(self.folder)
            dialogs = self.scheme_dialogs
        dialogs.select_scheme(self, name)
        assert self.state["scheme_override"] == name, self.state

    def close(self):
        requested = f"{self.sequence + 1}\nclose\n"
        command(self.folder, requested)
        self.wait_for_close(requested)

    def wait_for_close(self, requested):
        try:
            result = self.process.wait(timeout=10)
        except subprocess.TimeoutExpired as error:
            error.add_note(
                f"Close transition: pid={self.process.pid}, requested={requested!r}, "
                f"last_ack={self.state!r}, observed={observation_context(self.folder, self.process)!r}"
            )
            raise
        assert result == 0, f"Close exited with {result}: requested={requested!r}, last_ack={self.state!r}"

    def stop(self):
        if self.process.poll() is None:
            self.process.terminate()
            self.process.wait(timeout=10)


def linux_startup_resources(contexts):
    def read(path):
        try:
            return path.read_text(encoding="utf-8")
        except OSError as error:
            return f"unavailable: {error!r}"

    for context in contexts:
        context["linux"] = {name: read(Path("/proc") / str(context["pid"]) / name) for name in ("stat", "wchan")}
    try:
        cpu_count = os.process_cpu_count() or "unavailable: no available CPU count"
    except OSError as error:
        cpu_count = f"unavailable: {error!r}"
    try:
        affinity = sorted(os.sched_getaffinity(0))
    except OSError as error:
        affinity = f"unavailable: {error!r}"
    cgroup = read(Path("/proc/self/cgroup"))
    if cgroup.startswith("unavailable:"):
        quota = cgroup
    else:
        unified = next((line[3:] for line in cgroup.splitlines() if line.startswith("0::")), None)
        quota = (
            read(Path("/sys/fs/cgroup") / unified.lstrip("/") / "cpu.max")
            if unified is not None
            else "unavailable: no unified cgroup in /proc/self/cgroup"
        )
    return {
        "available_cpu_count": cpu_count,
        "affinity": affinity,
        "loadavg": read(Path("/proc/loadavg")),
        "cgroup_cpu_max": quota,
        "cpu_pressure": read(Path("/proc/pressure/cpu")),
        "io_pressure": read(Path("/proc/pressure/io")),
    }


def retain_startup_failure(error, report, processes, log_path):
    try:
        report.mkdir(parents=True, exist_ok=True)
        if log_path.parent != report:
            shutil.copy2(log_path, report / log_path.name)
        contexts = [observation_context(folder, process) for folder, process in processes]
        host = linux_startup_resources(contexts) if sys.platform == "linux" else None
        (report / "startup-failure.json").write_text(json.dumps(contexts, indent=2), encoding="utf-8")
        if host is not None:
            (report / "startup-host.json").write_text(json.dumps(host, indent=2), encoding="utf-8")
    except Exception as capture_error:
        error.add_note(f"Startup failure capture: {capture_error!r}")


class Process(Application):
    def __init__(
        self,
        executable,
        folder,
        environment,
        startup=None,
        arguments=(),
        cwd=None,
        log_path=None,
        *,
        capture_startup_failure=False,
    ):
        self.folder = folder
        self.folder.mkdir(parents=True, exist_ok=True)
        self.sequence = 0
        (folder / "state").unlink(missing_ok=True)
        args = [str(executable), "--observe", str(folder), *arguments]
        if startup is not None:
            args += ["--startup-file", str(startup)]
        log_path = log_path if log_path is not None else folder / "stderr.log"
        log_path.parent.mkdir(parents=True, exist_ok=True)
        self.log = log_path.open("wb")
        try:
            self.process = subprocess.Popen(args, env=environment, cwd=cwd, stdout=self.log, stderr=self.log)
            self.state = wait_state(
                folder,
                self.process,
                lambda state: (
                    state["sequence"] == "0" and (state["backend"] != "GdkWaylandDisplay" or state["active"] == "1")
                ),
            )
            assert self.state["shown"] == "1", self.state
        except BaseException as error:
            if hasattr(self, "process") and capture_startup_failure:
                retain_startup_failure(error, log_path.parent, [(folder, self.process)], log_path)
            try:
                if hasattr(self, "process"):
                    self.stop()
                else:
                    self.log.close()
            except Exception as cleanup_error:
                error.add_note(f"Startup failure cleanup: {cleanup_error!r}")
            raise

    @classmethod
    def attach(cls, folder, process, predicate):
        """Observe an existing child; its caller owns discovery and failure cleanup."""
        app = cls.__new__(cls)
        app.folder = folder
        app.sequence = 0
        app.process = process
        app.state = wait_state(folder, process, predicate)
        return app

    def stop(self):
        try:
            super().stop()
        finally:
            if hasattr(self, "log"):
                self.log.close()


class Child:
    def __init__(self, pid):
        self.pid = pid
        self.returncode = None
        self._handle = None
        if sys.platform == "win32":
            self._kernel = ctypes.WinDLL("kernel32", use_last_error=True)
            self._kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
            self._kernel.OpenProcess.restype = wintypes.HANDLE
            self._kernel.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
            self._kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
            self._kernel.WaitForSingleObject.restype = wintypes.DWORD
            self._kernel.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
            self._kernel.CloseHandle.argtypes = [wintypes.HANDLE]
            process_query_limited_information = 0x1000
            process_synchronize = 0x100000
            process_terminate = 0x0001
            self._handle = self._kernel.OpenProcess(
                process_query_limited_information | process_synchronize | process_terminate, False, pid
            )
            if not self._handle:
                raise ctypes.WinError(ctypes.get_last_error())

    def _close_handle(self):
        if self._handle:
            self._kernel.CloseHandle(self._handle)
            self._handle = None

    def __del__(self):
        self._close_handle()

    def poll(self):
        if self.returncode is not None:
            return self.returncode
        if sys.platform == "win32":
            wait_object_0 = 0
            wait_timeout = 258
            state = self._kernel.WaitForSingleObject(self._handle, 0)
            if state == wait_timeout:
                return None
            if state != wait_object_0:
                raise ctypes.WinError(ctypes.get_last_error())
            # Windows can publish the exit code before DLL teardown finishes.
            # Match Popen: cache a result only after this process is signaled.
            code = wintypes.DWORD()
            assert self._kernel.GetExitCodeProcess(self._handle, ctypes.byref(code))
            self.returncode = code.value
            self._close_handle()
        else:
            try:
                os.kill(self.pid, 0)
            except ProcessLookupError:
                self.returncode = 0
        return self.returncode

    def terminate(self):
        if sys.platform == "win32":
            if self.poll() is not None:
                return
            if not self._kernel.TerminateProcess(self._handle, 1):
                error = ctypes.get_last_error()
                # As with Popen, termination may race a child already exiting.
                code = wintypes.DWORD()
                still_active = 259
                if not self._kernel.GetExitCodeProcess(self._handle, ctypes.byref(code)) or code.value == still_active:
                    raise ctypes.WinError(error)
            return
        os.kill(self.pid, signal.SIGTERM)

    def wait(self, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.poll() is not None:
                return self.returncode
            time.sleep(0.01)
        raise subprocess.TimeoutExpired(f"child {self.pid}", timeout)


def wait_child(root, previous=()):
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        for path in root.iterdir():
            if path.name not in previous and path.name.isdigit() and (path / "state").exists():
                # Match Process startup: the first Wayland snapshot can precede
                # the native decoration/layout configuration.
                return Process.attach(
                    path,
                    Child(int(path.name)),
                    lambda state: (
                        state["sequence"] == "0" and (state["backend"] != "GdkWaylandDisplay" or state["active"] == "1")
                    ),
                )
        time.sleep(0.01)
    raise AssertionError("Restart/New Window did not produce an observed independent child")
