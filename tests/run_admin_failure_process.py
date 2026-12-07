"""Run real elevation failure commands from disposable native executable copies."""

import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("scenario", choices=("save-failure", "missing-executable"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="run-admin-failure-") as directory:
        executable = Path(directory).resolve() / args.executable.name
        shutil.copy2(args.executable.resolve(), executable)
        return subprocess.run([str(executable), args.scenario], timeout=20, check=False).returncode


if __name__ == "__main__":
    raise SystemExit(main())
