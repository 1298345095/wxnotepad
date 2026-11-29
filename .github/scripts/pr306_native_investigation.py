"""Repeat the two observed PR 306 native failures in independent private sessions."""

import argparse
import json
import os
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def repeat_worker(arguments, worker):
    directory = arguments.report_dir / f"worker-{worker:02}"
    directory.mkdir()
    environment = dict(os.environ)
    if arguments.coverage:
        coverage = directory / "gcov"
        coverage.mkdir()
        environment.update(GCOV_PREFIX=str(coverage), GCOV_PREFIX_STRIP="0")
    summary = {"worker": worker, "requested_runs": arguments.runs, "success": False, "results": []}

    def publish():
        (directory / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")

    publish()
    for attempt in range(1, arguments.runs + 1):
        reports = directory / f"attempt-{attempt:03}"
        log = directory / f"attempt-{attempt:03}.log"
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
            "^" + re.escape(arguments.test_name) + "$",
            "--jobs",
            "1",
            "--report-dir",
            str(reports),
        ]
        record = {"attempt": attempt, "command": command, "log": str(log), "exit_code": None}
        summary["results"].append(record)
        publish()
        print(f"Worker {worker}, attempt {attempt}/{arguments.runs}: {arguments.test_name}", flush=True)
        started = time.monotonic()
        with log.open("wb") as output:
            try:
                result = subprocess.run(
                    command, cwd=ROOT, env=environment, stdout=output, stderr=subprocess.STDOUT, check=False
                )
                record["exit_code"] = result.returncode
            except OSError as error:
                record["launch_error"] = str(error)
                output.write(f"Could not start the registered test wrapper: {error}\n".encode("utf-8"))
        record["seconds"] = round(time.monotonic() - started, 3)
        publish()
        print(
            f"Worker {worker}, attempt {attempt}: exit={record['exit_code']}, "
            f"elapsed={record['seconds']}s, log={log}",
            flush=True,
        )
        if record["exit_code"] != 0:
            print(f"Worker {worker} stopped at its first failure. Full output: {log}", flush=True)
            lines = log.read_text(encoding="utf-8", errors="replace").splitlines()
            if len(lines) > 100:
                lines = lines[:50] + [f"... full output retained in {log} ..."] + lines[-50:]
            print("\n".join(lines), flush=True)
            return summary
    summary["success"] = True
    publish()
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backend", choices=("x11", "wayland"), required=True)
    parser.add_argument("--cmake-dir", type=Path, required=True)
    parser.add_argument(
        "--test", dest="test_name", choices=("native_file_drop_overlap", "original_search_continuation"), required=True
    )
    parser.add_argument("--report-dir", type=Path, required=True)
    parser.add_argument("--coverage", action="store_true", help="Keep each worker's GCC profiles separate")
    parser.add_argument("--workers", type=int, choices=range(1, 5), default=4)
    parser.add_argument("--runs", type=int, choices=range(1, 21), default=20)
    arguments = parser.parse_args()
    arguments.cmake_dir = arguments.cmake_dir.resolve()
    arguments.report_dir = arguments.report_dir.resolve()
    arguments.report_dir.mkdir(parents=True, exist_ok=False)
    summary = {"backend": arguments.backend, "test": arguments.test_name, "workers": [], "success": False}
    with ThreadPoolExecutor(max_workers=arguments.workers) as executor:
        futures = [executor.submit(repeat_worker, arguments, worker) for worker in range(1, arguments.workers + 1)]
        for future in as_completed(futures):
            summary["workers"].append(future.result())
            summary["workers"].sort(key=lambda item: item["worker"])
            (arguments.report_dir / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    summary["success"] = all(worker["success"] for worker in summary["workers"])
    (arguments.report_dir / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    print(
        json.dumps(
            {
                "backend": arguments.backend,
                "test": arguments.test_name,
                "success": summary["success"],
                "workers": [
                    {
                        "worker": worker["worker"],
                        "success": worker["success"],
                        "attempts": len(worker["results"]),
                        "last_exit_code": worker["results"][-1]["exit_code"],
                        "last_log": worker["results"][-1]["log"],
                    }
                    for worker in summary["workers"]
                ],
            },
            indent=2,
        ),
        flush=True,
    )
    return 0 if summary["success"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
