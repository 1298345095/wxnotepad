"""Seven remaining Windows codecs through packaged source/current file lifecycles."""

import argparse
from pathlib import Path

import single_byte_encoding_process as lifecycle

# Independent original byte samples; source/current child expectations use the
# pinned original's automatic CP1252 reload before applying current UTF-8.
CODECS = (
    (1253, "wInDoWs_1253", b"\xc1\xe1\r\n", "Αα\r\n", "Áá\r\n"),
    (1254, "cp1254", b"\xd0\xfd\r\n", "Ğı\r\n", "Ðý\r\n"),
    (1255, "windows1255", b"\xe0\xfa\r\n", "את\r\n", "àú\r\n"),
    (1256, "cp1256", b"\xc7\xe1\r\n", "ال\r\n", "Çá\r\n"),
    (1257, "windows-1257", b"\xc0\xe0\r\n", "Ąą\r\n", "Àà\r\n"),
    (1258, "cp1258", b"\xd5\xf5\r\n", "Ơơ\r\n", "Õõ\r\n"),
    (874, "tis620", b"\xa1\xa2\r\n", "กข\r\n", "¡¢\r\n"),
)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    lifecycle.CODECS = CODECS
    lifecycle.run(parser.parse_args())
