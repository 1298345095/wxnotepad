"""Original CP20000 packaged numeric config, CLI and source/current process handoffs."""

import argparse
from pathlib import Path

import single_byte_encoding_process as lifecycle
from cjk_current_process_helpers import CurrentEncodingCase, run_current_handoffs

# Independent original Open/Save and New Window observations, encoding_321.
FIXTURES = Path(__file__).parent / "fixtures/encoding_321"
CURRENT_CODECS = (
    (
        20000,
        "x-Chinese-CNS",
        bytes.fromhex("c4a1c4a30d0a"),
        bytes.fromhex("e4b880e4b8810d0a").decode(),
        bytes.fromhex("c4a1c4a30d0a").decode(),
    ),
)


SOURCE_CODECS = (
    (
        20000,
        "x-Chinese-CNS",
        bytes.fromhex("c4a1c4a3a1210d0a"),
        bytes.fromhex("e4b880e4b881e4b9820d0a").decode(),
        (FIXTURES / "source-process.child.utf8").read_bytes().decode(),
    ),
)


def run_current(args):
    def cases():
        for page, _, original_bytes, text, _ in CURRENT_CODECS:
            yield CurrentEncodingCase(
                page=page,
                source=text.encode(),
                parent_saved=original_bytes,
                child_utf8=(FIXTURES / "legacy-current.child.utf8").read_bytes(),
                child_saved=(FIXTURES / "legacy-current.child.saved.bin").read_bytes(),
                child_eol_mode="0",
            )

    run_current_handoffs(
        args,
        cases(),
        temporary_prefix="chinese-cns-current-",
        configuration="DefaultEncoding=1252\nFileWatchingMode=0\n[Suppressed Messages]\nMsgConv3=1\n",
        cleanup_message="Owned CNS current cleanup",
        success_message="PASS: CP{page} {transition} original legacy-current source decoding, read-only and real bytes",
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--current", action="store_true")
    args = parser.parse_args()
    if args.current:
        run_current(args)
    else:
        lifecycle.CODECS = SOURCE_CODECS
        lifecycle.run(args)
