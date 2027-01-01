"""Run the public importer and compare its generated scheme headers with the checkout."""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def source_argument(description):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--source", type=Path, required=True)
    return parser.parse_args().source


def import_schemes(source, *schemes):
    with tempfile.TemporaryDirectory() as directory:
        subprocess.run(
            [
                sys.executable,
                ROOT / "tools/schemes/update_schemes.py",
                "--source",
                source,
                "--output-dir",
                directory,
                "--schemes",
                *schemes,
            ],
            check=True,
        )
        headers = {}
        for scheme in schemes:
            name = scheme.lower()
            filename = f"{name}_scheme_data.h"
            content = (Path(directory) / filename).read_text(encoding="utf-8")
            assert content == (ROOT / "src/syntax/generated" / filename).read_text(encoding="utf-8"), filename
            headers[name] = content
        return headers
