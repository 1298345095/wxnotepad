"""Run the unchanged registered case in four independent native sessions."""

import concurrent.futures
import json
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPORTS = ROOT / ".ci/reports/search-seeding-reproduction"
BUILD = ROOT / ".ci/build/coverage-cmake"


def attempt(index):
    report = REPORTS / f"attempt-{index:02d}"
    log = REPORTS / f"attempt-{index:02d}.log"
    command = [
        sys.executable,
        "-X",
        "utf8",
        str(ROOT / ".github/scripts/ci.py"),
        "test",
        "--backend",
        "x11",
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
        "attempt": index,
        "exit_code": result.returncode,
        "elapsed_s": time.monotonic() - started,
        "command": command,
        "log": str(log.relative_to(ROOT)),
    }
    print(json.dumps(record), flush=True)
    if result.returncode:
        print(log.read_text(encoding="utf-8"), flush=True)
    return record


def main():
    REPORTS.mkdir(parents=True)
    results = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as workers:
        for group in range(3):
            batch = list(workers.map(attempt, range(group * 4 + 1, group * 4 + 5)))
            results.extend(batch)
            (REPORTS / "summary.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
            if any(record["exit_code"] for record in batch):
                return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
