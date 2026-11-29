"""Replay the original four CI shard prefixes with their recorded case order."""

import argparse
import json
import re
import subprocess
import sys
import time
from pathlib import Path

from ci import test_shards

ROOT = Path(__file__).resolve().parents[2]
PLAN = ROOT / ".github/diagnostics/pr306-native-prefix-plan.json"


def read_plan(path):
    recorded = json.loads(path.read_text(encoding="utf-8"))
    shards = recorded["shards"]
    if [item["shard"] for item in shards] != [1, 2, 3, 4] or any(len(item["tests"]) != 64 for item in shards):
        raise SystemExit("The replay requires exactly the original four 64-case shard prefixes")
    names = [name for row in zip(*(item["tests"] for item in shards), strict=True) for name in row]
    if len(set(names)) != 256:
        raise SystemExit("The recorded prefix contains duplicate test names")
    if shards[1]["tests"][-2:] != ["original_search_continuation", "native_file_drop_overlap"]:
        raise SystemExit("The recorded second shard must end with the two observed failure cases")
    for index, shard in enumerate(shards):
        if names[index::4] != shard["tests"]:
            raise SystemExit("Interleaving the recorded prefixes changed the original shard order")
    return recorded, names


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", choices=("x11", "wayland"), required=True)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument("--plan", type=Path, default=PLAN)
    parser.add_argument("--report-dir", type=Path, required=True)
    parser.add_argument("--runs", type=int, choices=(1, 2, 3), default=3)
    arguments = parser.parse_args()
    arguments.cmake_dir = arguments.cmake_dir.resolve()
    reports = arguments.report_dir.resolve()
    reports.mkdir(parents=True, exist_ok=False)
    recorded, names = read_plan(arguments.plan)
    expected = recorded["shards"]
    write_json(reports / "recorded-prefix.json", recorded)
    expression = "^(" + "|".join(re.escape(name) for name in names) + ")$"
    actual = [
        {"shard": index, "tests": selected}
        for index, (_, selected) in enumerate(
            test_shards(arguments.cmake_dir, expression, 4, reports / "selection-check"), 1
        )
    ]
    write_json(reports / "configured-prefix-plan.json", actual)
    if actual != expected:
        raise SystemExit("Configured CTest selection differs from the recorded four shard prefixes")
    print("Verified all 256 registered cases retain their original four-shard order.", flush=True)
    summary = {"backend": arguments.backend, "requested_runs": arguments.runs, "success": False, "results": []}
    write_json(reports / "summary.json", summary)
    for attempt in range(1, arguments.runs + 1):
        directory = reports / f"attempt-{attempt:02}"
        log = reports / f"attempt-{attempt:02}.log"
        command = [
            sys.executable,
            "-X",
            "utf8",
            str(ROOT / ".github/scripts/ci.py"),
            "test",
            "--backend",
            arguments.backend,
            "--cmake-dir",
            str(arguments.cmake_dir),
            "--tests",
            expression,
            "--jobs",
            "4",
            "--report-dir",
            str(directory),
        ]
        record = {"attempt": attempt, "command": command, "log": str(log), "exit_code": None}
        summary["results"].append(record)
        write_json(reports / "summary.json", summary)
        print(f"Prefix attempt {attempt}/{arguments.runs}: four private sessions, 64 serial cases each", flush=True)
        started = time.monotonic()
        with log.open("wb") as output:
            result = subprocess.run(command, cwd=ROOT, stdout=output, stderr=subprocess.STDOUT, check=False)
        record.update(exit_code=result.returncode, seconds=round(time.monotonic() - started, 3))
        actual_plan = directory / f"{arguments.backend}-test-plan.json"
        record["plan_matches"] = actual_plan.is_file() and json.loads(actual_plan.read_text()) == expected
        write_json(reports / "summary.json", summary)
        print(
            f"Prefix attempt {attempt}: exit={result.returncode}, plan_matches={record['plan_matches']}, "
            f"elapsed={record['seconds']}s, full log={log}",
            flush=True,
        )
        if result.returncode or not record["plan_matches"]:
            lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
            signals = [
                line for line in lines if any(text in line for text in ("FAIL:", "***", "tests failed", "ERROR"))
            ]
            print("\n".join(signals[:80] + lines[-40:]), flush=True)
            return 1
    summary["success"] = True
    write_json(reports / "summary.json", summary)
    print(f"All {arguments.runs} complete prefix replays passed; summary: {reports / 'summary.json'}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
