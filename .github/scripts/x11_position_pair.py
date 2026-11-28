"""Diagnostic replay of the two actual peers active at main's geometry failure."""

import json
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MODE, PACKAGE, REPORT = sys.argv[1], Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve()
REPORT.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(ROOT / "tests"))


def prebuilt(_executable, _cmake, output, *_reports):
    destination = output / "artifact"
    shutil.copytree(PACKAGE, destination)
    return destination / "wxnotepad"


def phase(label):
    print(json.dumps({"phase": label, "monotonic": time.monotonic()}), flush=True)


if MODE in ("topmost", "calculation"):
    if MODE == "topmost":
        import always_on_top_process as case

        arguments = ["--cmake-dir", str(ROOT), "--installed"]
    else:
        import calculate_expression_packaged as case

        arguments = ["--cmake", str(ROOT), "--evidence", str(REPORT / "calculation")]
    case.bundle_application = prebuilt
    sys.argv = [str(ROOT / "tests" / case.__file__), str(PACKAGE / "wxnotepad"), *arguments]
    phase(f"{MODE}-start")
    case.main()
    phase(f"{MODE}-finish")
    raise SystemExit(0)

assert MODE in ("pair", "suffix")
processes = []
logs = []


def start(name, command, budget):
    log = (REPORT / f"{name}.log").open("w", encoding="utf-8")
    logs.append(log)
    if name == "topmost":
        command = [sys.executable, str(ROOT / "tests/managed_x11_session.py"), *command]
    private = [
        sys.executable,
        str(ROOT / "tools/xvfb_session.py"),
        "dbus-run-session",
        "--",
        sys.executable,
        str(ROOT / "tools/clipboard_isolated.py"),
        "x11",
        *command,
    ]
    if name == "position" and MODE == "suffix":
        private = command  # ci.py supplies the original private display/session.
    process = subprocess.Popen(private, stdout=log, stderr=subprocess.STDOUT)
    processes.append((name, process, time.monotonic(), budget))
    phase(f"launched-{name}")


try:
    # Actual ordinary-CI order: installed topmost starts about 5s before the
    # position case; calculation starts about 2s before it. Each has a private
    # display and D-Bus, as in the independent concurrent CI shards.
    if MODE == "suffix":
        start(
            "position",
            [
                sys.executable,
                str(ROOT / ".github/scripts/ci.py"),
                "test", "--backend", "x11", "--jobs", "1",
                "--tests",
                "^(original_always_on_top_1028|native_managed_x11_readiness|packaged_code_format_localization|original_window_position_process)$",
                "--report-dir", str(REPORT / "suffix"),
            ],
            330,
        )
        time.sleep(2)
        start("topmost", [sys.executable, __file__, "topmost", str(PACKAGE), str(REPORT)], 120)
        time.sleep(3)
        start("calculation", [sys.executable, __file__, "calculation", str(PACKAGE), str(REPORT)], 180)
    else:
        start("topmost", [sys.executable, __file__, "topmost", str(PACKAGE), str(REPORT)], 120)
        time.sleep(3)
        start("calculation", [sys.executable, __file__, "calculation", str(PACKAGE), str(REPORT)], 180)
        time.sleep(2)
        start(
            "position",
            [
                sys.executable,
                str(ROOT / "tests/managed_x11_session.py"),
                sys.executable,
                str(ROOT / ".github/scripts/x11_position_probe.py"),
                str(ROOT),
                str(PACKAGE / "wxnotepad"),
                "full",
            ],
            90,
        )
    results = {}
    for name, process, began, budget in reversed(processes):
        results[name] = process.wait(timeout=max(0, budget - (time.monotonic() - began)))
        phase(f"finished-{name}-{results[name]}")
    print(json.dumps({"results": results}), flush=True)
    raise SystemExit(0 if all(code == 0 for code in results.values()) else 1)
finally:
    for _name, process, _began, _budget in processes:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=3)
    for log in logs:
        log.close()
