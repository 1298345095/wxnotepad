"""Independently check real native Pinyin direction lifecycle and saved file bytes."""

import argparse
import configparser
import json
import os
import subprocess
import tempfile
from pathlib import Path

ORIGINAL_BYTES = bytes.fromhex("ff fe 61 00 62 00 63 00 20 00 d0 05 d1 05 d2 05 20 00 31 00 32 00 33 00")
COMMIT_BYTES = {
    0: bytes.fromhex("ff fe 61 00 62 00 63 00 20 00 6e 00 69 00 20 00 d0 05 d1 05 d2 05 20 00 31 00 32 00 33 00"),
    1: bytes.fromhex("ff fe 61 00 62 00 63 00 20 00 60 4f d0 05 d1 05 d2 05 20 00 31 00 32 00 33 00"),
}
CHECKPOINTS = (
    "initial",
    "before-menu",
    "after-settings-open",
    "after-common-navigation",
    "before-direction-leaf",
    "after-direction-leaf",
    "after-space",
    "after-one-undo",
    "second-active-preedit",
    "after-escape",
    "final",
)


def run(args):
    args.evidence.mkdir(parents=True, exist_ok=True)
    args.evidence = Path(tempfile.mkdtemp(prefix="native-", dir=args.evidence)).resolve()
    original = args.evidence / "expected-original.bin"
    committed = args.evidence / "expected-commit.bin"
    original.write_bytes(ORIGINAL_BYTES)
    committed.write_bytes(COMMIT_BYTES[args.inline_mode])
    document = args.evidence / "mixed.txt"
    document.write_bytes(ORIGINAL_BYTES)
    config = args.evidence / "wxnotepad.ini"
    config.write_text(
        "[Settings]\nSaveSettings=0\nWarnLineEndings=0\nFileWatchingMode=0\nWordWrap=0\nEscFunction=0\n"
        f"RenderingTechnology={args.technology}\nBidirectional=1\nEditLayoutRTL=0\nUseInlineIME={args.inline_mode}\n"
        "[Settings2]\nUILanguage=1033\n",
        encoding="utf-16",
        newline="\r\n",
    )
    imported = config.read_bytes()
    (args.evidence / "imported-config.bin").write_bytes(imported)
    with (
        (args.evidence / "native.stdout.txt").open("wb") as stdout,
        (args.evidence / "native.stderr.txt").open("wb") as stderr,
    ):
        result = subprocess.run(
            [str(args.executable.resolve()), str(args.technology), str(args.inline_mode), str(args.evidence.resolve())],
            stdout=stdout,
            stderr=stderr,
            timeout=60,
        )
    if result.returncode == 77:
        return 77
    assert result.returncode == 0, (result.returncode, args.evidence)
    stages = {name: json.loads((args.evidence / f"{name}.json").read_text(encoding="utf-8")) for name in CHECKPOINTS}
    initial = stages["initial"]
    assert initial["hwnd"] and initial["himc"], initial
    assert all(
        all(stage[field] == initial[field] for field in ("hwnd", "himc", "keyboard_layout", "ime_interaction"))
        for stage in stages.values()
    ), "The candidate keeps its own original HWND/HIMC and IME mode throughout the actual lifecycle"
    before, after = stages["before-direction-leaf"], stages["after-direction-leaf"]
    assert all(
        before[field] == after[field]
        for field in (
            "document_hex",
            "preedit_hex",
            "imm_preedit_hex",
            "committed_hex",
            "composing",
            "ended",
            "dirty",
            "can_undo",
            "can_redo",
        )
    ), "The direction leaf preserves the state left by common native menu navigation"
    assert stages["before-menu"]["composing"] == 1 and stages["before-menu"]["preedit_hex"] == "6e69"
    common = stages["after-common-navigation"]
    assert common["composing"] == args.inline_mode
    assert bool(common["ended"]) == (not args.inline_mode)
    assert common["document_hex"] == "616263206e69d790d791d79220313233"
    for name, expected in (
        ("saved-commit.bin", COMMIT_BYTES[args.inline_mode]),
        ("saved-undo.bin", ORIGINAL_BYTES),
        ("saved-cancel.bin", ORIGINAL_BYTES),
        ("mixed.txt", ORIGINAL_BYTES),
    ):
        assert (args.evidence / name).read_bytes() == expected, (name, expected.hex())
    # Read the selected original keys independently; ordinary window placement may
    # be updated on close even with exit saving disabled.
    stored = configparser.ConfigParser()
    stored.read(config, encoding="utf-16")
    assert stored["Settings"].getint("RenderingTechnology") == args.technology
    assert stored["Settings"].getint("Bidirectional") == 1
    assert stored["Settings"].getint("EditLayoutRTL") == 0
    assert stored["Settings"].getint("UseInlineIME") == args.inline_mode
    print(
        f"PASS: real Pinyin technology={args.technology} inline={args.inline_mode}; checkpoints, HWND/HIMC and exact saved bytes"
    )
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--technology", type=int, choices=(0, 1), required=True)
    parser.add_argument("--inline-mode", type=int, choices=(0, 1), required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    args = parser.parse_args()
    if not os.environ.get("WXNOTEPAD_TEST_PINYIN"):
        print("SKIP: real Pinyin requires WXNOTEPAD_TEST_PINYIN=1")
        return 77
    return run(args)


if __name__ == "__main__":
    raise SystemExit(main())
