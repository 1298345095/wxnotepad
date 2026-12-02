"""Korean/Chinese ISO-2022 numeric config, original aliases and process handoffs."""

import argparse
from pathlib import Path

import single_byte_encoding_process as lifecycle
from cjk_current_process_helpers import CurrentEncodingCase, run_current_handoffs
from iso2022_raw_process_helpers import RawIsoCase, run_raw_handoffs

# Captured original parent bytes; internal source/current uses approved separate
# source decoding, instead of replaying an unrelated current encoding on disk.
CODECS = (
    (50225, "csiso2022kr", bytes.fromhex("1b2429430e3021332a0f410d0a"), "가나A\r\n", "가나A\r\n"),
    (50227, "x_cp50227", bytes.fromhex("1b2429410e56504e440f410d0a"), "中文A\r\n", "中文A\r\n"),
    (50229, "ISO_2022_CN", bytes.fromhex("1b2429470e44211b242a4821260f410d0a"), "一万A\r\n", "一万A\r\n"),
)
_original_settings = lifecycle.settings


def iso_settings(path, preference, extra="", **kwargs):
    # Seven-bit default decoding retains the original ASCII preference contract.
    return _original_settings(path, preference, extra + "\nLoadASCIIasUTF8=0\n", **kwargs)


def run_current(args):
    cases = (
        CurrentEncodingCase(
            page=page,
            source=text.encode(),
            parent_saved=encoded,
            child_utf8=text.encode(),
            child_saved=encoded,
            child_eol_mode="0",
        )
        for page, _, encoded, text, _ in CODECS
    )
    run_current_handoffs(
        args,
        cases,
        temporary_prefix="iso2022-kr-cn-current-",
        configuration="DefaultEncoding=1252\nLoadASCIIasUTF8=0\nFileWatchingMode=0\n",
        cleanup_message="Owned Korean/Chinese ISO-2022 current process cleanup",
        success_message="PASS: CP{page} {transition} separate UTF-8 disk source and original current Save bytes",
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--current", action="store_true")
    parser.add_argument("--raw", action="store_true")
    args = parser.parse_args()
    if args.raw:
        raw = bytes.fromhex("80c2a3ff")
        cases = (
            RawIsoCase(page, alias, source + raw, text.encode() + raw, source + raw)
            for page, alias, source, text, _ in CODECS
        )
        run_raw_handoffs(args, cases)
    elif args.current:
        run_current(args)
    else:
        lifecycle.CODECS = CODECS
        lifecycle.settings = iso_settings
        lifecycle.run(args)
