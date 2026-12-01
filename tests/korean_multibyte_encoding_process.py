"""Original EUC-KR and Johab config, CLI and process handoff workflows."""

import argparse
from pathlib import Path

import single_byte_encoding_process as lifecycle

# Independent original F9/New Window observations, retained in encoding_319.
CODECS = (
    (51949, "euc-kr", b"\xb0\xa1\xf9\xd3\r\n", "가漢\r\n", "°¡ùÓ\r\n"),
    (1361, "johab", b"\x88\x61\xf7\xd3\r\n", "가漢\r\n", "ˆa÷Ó\r\n"),
)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    lifecycle.CODECS = CODECS
    lifecycle.run(parser.parse_args())
