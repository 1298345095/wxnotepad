"""Compare original and candidate dispatch using the registered native case."""

import concurrent.futures
import json
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPORTS = ROOT / ".ci/reports/search-seeding-reproduction"
BUILD = ROOT / ".ci/build/coverage-cmake"
SOURCE = ROOT / "tests/search_seeding.cpp"
CONTROL = "2971f2f0d0226e8b2d5506fa6816007be3642850"


def attempt(label, backend, index):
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
        "^original_find_query_seeding$",
        "--jobs",
        "1",
        "--report-dir",
        str(report),
    ]
    started = time.monotonic()
    with log.open("w", encoding="utf-8") as output:
        result = subprocess.run(command, cwd=ROOT, stdout=output, stderr=subprocess.STDOUT)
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
        for line in native_log.read_text(encoding="utf-8").splitlines():
            if "SEEDING_GESTURE_PROBE" in line:
                print(f"{label}/{backend}/{index:02d}: {line}", flush=True)
    if result.returncode:
        print(log.read_text(encoding="utf-8"), flush=True)
    return record


def measure(label, backend, groups):
    results = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as workers:
        for group in range(groups):
            futures = [workers.submit(attempt, label, backend, index) for index in range(group * 4 + 1, group * 4 + 5)]
            batch = [future.result() for future in futures]
            results.extend(batch)
            (REPORTS / f"{label}-{backend}-summary.json").write_text(
                json.dumps(results, indent=2) + "\n", encoding="utf-8"
            )
    return results


def build(label):
    command = ["cmake", "--build", str(BUILD), "--config", "Release", "--parallel", "--target", "search_seeding"]
    print(f"Building {label}: {command}", flush=True)
    log = REPORTS / f"{label}-build.log"
    with log.open("w", encoding="utf-8") as output:
        result = subprocess.run(command, cwd=ROOT, stdout=output, stderr=subprocess.STDOUT)
    if result.returncode:
        print(log.read_text(encoding="utf-8"), flush=True)
    result.check_returncode()


def main():
    REPORTS.mkdir(parents=True)
    candidate = SOURCE.read_bytes()
    control = subprocess.check_output(["git", "show", f"{CONTROL}:tests/search_seeding.cpp"], cwd=ROOT)
    (REPORTS / "control-source.cpp").write_bytes(control)
    (REPORTS / "candidate-source.cpp").write_bytes(candidate)
    results = []
    try:
        SOURCE.write_bytes(control)
        build("control")
        results.extend(measure("control", "x11", 2))
    finally:
        SOURCE.write_bytes(candidate)
    build("candidate")
    results.extend(measure("candidate", "x11", 3))
    results.extend(measure("candidate", "wayland", 1))
    (REPORTS / "summary.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    return int(any(record["exit_code"] for record in results))


if __name__ == "__main__":
    raise SystemExit(main())
