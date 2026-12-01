"""Korean current encoding handoffs reinterpret an independently UTF-8 source."""

import argparse
from pathlib import Path

from cjk_current_process_helpers import CurrentEncodingCase, run_current_handoffs
from korean_multibyte_encoding_process import CODECS


def run(args, *, codecs=CODECS, fixtures=None, child_eol_mode=None):
    fixtures = fixtures or Path(__file__).parent / "fixtures/encoding_319"

    def cases():
        for page, _, original_bytes, text, _ in codecs:
            yield CurrentEncodingCase(
                page=page,
                source=text.encode(),
                parent_saved=original_bytes,
                child_utf8=(fixtures / f"cp{page}.current.utf8").read_bytes().decode().encode(),
                child_saved=(fixtures / f"cp{page}.current.saved.bin").read_bytes(),
                child_eol_mode=child_eol_mode,
            )

    run_current_handoffs(
        args,
        cases(),
        temporary_prefix="korean-multibyte-current-",
        configuration="DefaultEncoding=1252\nFileWatchingMode=0\n",
        cleanup_message="Owned Korean multibyte current cleanup",
        success_message="PASS: CP{page} {transition} original legacy-current source decoding, read-only and real bytes",
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    run(parser.parse_args(), child_eol_mode="2")
