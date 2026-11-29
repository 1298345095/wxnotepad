"""Retain real native results for the newly failed coverage cases."""

import concurrent.futures
import json
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / ".ci/build/coverage-cmake"
REPORTS = ROOT / ".ci/reports/ci-followup"
WINDOW_SOURCE = ROOT / "tests/window_position.cpp"
WINDOW_CANDIDATE = ROOT / ".github/diagnostics/window_position_candidate.cpp"
CLIPBOARD_GROUPS = [
    ["original_read_only_clipboard", "original_path_text_clipboard"],
    ["original_clipboard_shapes", "original_clipboard_utilities"],
    ["original_current_line_clipboard", "original_clipboard_swap"],
    ["original_line_clipboard_commands", "original_clipboard_swap_default_encoding"],
]


def attempt(label, backend, index, tests):
    report = REPORTS / f"{label}-{backend}-{index:02d}"
    log = report.with_suffix(".log")
    command = [
        sys.executable,
        "-X",
        "utf8",
        str(ROOT / ".github/scripts/ci.py"),
        "test",
        "--backend",
        backend,
        "--cmake-dir",
        str(BUILD),
        "--tests",
        "^(" + "|".join(tests) + ")$",
        "--jobs",
        "1",
        "--report-dir",
        str(report),
    ]
    environment = dict(os.environ, WXNOTEPAD_CLIPBOARD_PROTOCOL_PROBE="1")
    started = time.monotonic()
    with log.open("w", encoding="utf-8") as output:
        result = subprocess.run(command, cwd=ROOT, env=environment, stdout=output, stderr=subprocess.STDOUT)
    record = {
        "label": label,
        "backend": backend,
        "attempt": index,
        "exit_code": result.returncode,
        "elapsed_s": time.monotonic() - started,
        "command": command,
        "log": str(log.relative_to(ROOT)),
    }
    print(json.dumps(record), flush=True)
    for native_log in report.rglob("LastTest.log"):
        for line in native_log.read_text(encoding="utf-8", errors="replace").splitlines():
            if "position-observation" in line or "FAIL:" in line:
                print(f"{label}/{backend}/{index:02d}: {line}", flush=True)
    if result.returncode:
        print(log.read_text(encoding="utf-8", errors="replace"), flush=True)
    return record


def parallel_attempts(label, backend, groups):
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as workers:
        futures = [workers.submit(attempt, label, backend, index, tests) for index, tests in enumerate(groups, 1)]
        results = [future.result() for future in futures]
    (REPORTS / f"{label}-{backend}-summary.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    return results


def main():
    REPORTS.mkdir(parents=True)
    results = parallel_attempts("window-control", "x11", [["original_window_position"]] * 8)
    (REPORTS / "window-control-source.cpp").write_bytes(WINDOW_SOURCE.read_bytes())
    if WINDOW_CANDIDATE.exists():
        candidate = WINDOW_CANDIDATE.read_bytes()
        (REPORTS / "window-candidate-source.cpp").write_bytes(candidate)
        WINDOW_SOURCE.write_bytes(candidate)
        subprocess.run(
            ["cmake", "--build", str(BUILD), "--config", "Release", "--parallel", "--target", "window_position"],
            cwd=ROOT,
            check=True,
        )
        results.extend(parallel_attempts("window-candidate", "x11", [["original_window_position"]] * 8))
        results.extend(parallel_attempts("window-candidate", "wayland", [["original_window_position"]] * 4))
    for batch in range(2):
        results.extend(parallel_attempts(f"clipboard-control-{batch + 1}", "x11", CLIPBOARD_GROUPS))
        (REPORTS / "summary.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    return int(any(record["exit_code"] for record in results))


if __name__ == "__main__":
    raise SystemExit(main())
