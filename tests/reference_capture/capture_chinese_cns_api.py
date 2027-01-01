"""Record Windows Chinese CNS conversion tables independently of wxnotepad."""

import json
import sys
from pathlib import Path

from capture_mac_cjk_api import WindowsCodePage, capture_page, page_summary, windows_converter

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.common.report_paths import report_path  # noqa: E402 -- Initialize the repository root path first.


def main():
    output = report_path(Path(sys.argv[1]), Path.cwd().resolve())
    output.mkdir(parents=True)
    kernel = windows_converter()
    summary = []
    for page in (20000,):
        codec = WindowsCodePage(kernel, page)
        row = capture_page(codec)
        report_path(output / f"cp{page}.json", output).write_text(json.dumps(row, ensure_ascii=True), encoding="utf-8")
        strict_validity = bytes(value is not None for value in row["strict_single"])
        strict_validity += bytes(codec.decode(value.to_bytes(2, "big"), True) is not None for value in range(65536))
        report_path(output / f"cp{page}.strict.bin", output).write_bytes(strict_validity)
        summary.append(page_summary(row))
    report_path(output / "summary.json", output).write_text(
        json.dumps(summary, ensure_ascii=True, indent=2), encoding="utf-8"
    )
    print(json.dumps(summary, ensure_ascii=True, indent=2))


if __name__ == "__main__":
    main()
