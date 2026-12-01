"""Original CP20932 packaged numeric config, CLI and source/current process handoffs."""

import argparse
from pathlib import Path

import single_byte_encoding_process as lifecycle
from cjk_current_process_helpers import CurrentEncodingCase, run_current_handoffs

# Independent original Open/Save and New Window observations, encoding_318.
CODECS = (
    (
        20932,
        "euc-jp",
        bytes.fromhex("c6fccbdc8eb60d0a"),
        bytes.fromhex("e697a5e69cacefbdb60d0a").decode(),
        bytes.fromhex("c386c3bcc38bc39cc5bdc2b60d0a").decode(),
    ),
)


def run_current(args):
    fixtures = Path(__file__).parent / "fixtures/encoding_318"

    def cases():
        for page, _, original_bytes, text, _ in CODECS:
            yield CurrentEncodingCase(
                page=page,
                source=text.encode(),
                parent_saved=original_bytes,
                child_utf8=(fixtures / "legacy-current.child.utf8").read_bytes().decode().encode(),
                child_saved=(fixtures / "legacy-current.child.saved.bin").read_bytes(),
                child_eol_mode="0",
            )

    run_current_handoffs(
        args,
        cases(),
        temporary_prefix="remaining-windows-current-",
        configuration="DefaultEncoding=1252\nFileWatchingMode=0\n[Suppressed Messages]\nMsgConv3=1\n",
        cleanup_message="Owned remaining-Windows current cleanup",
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
        lifecycle.CODECS = CODECS
        lifecycle.run(args)
