"""ISO and KOI8 identities through real packaged config, CLI, New Window and Restart."""

import argparse
from pathlib import Path

import single_byte_encoding_process as lifecycle

# Literal original samples (four approved extensions use Unicode Consortium fixtures).
CODECS = (
    (28592, "ISO-8859-2", b"\xa1\xb1\r\n", "Ąą\r\n", "¡±\r\n"),
    (28593, "ISO-8859-3", b"\xa1\xb1\r\n", "Ħħ\r\n", "¡±\r\n"),
    (28594, "ISO-8859-4", b"\xa1\xb1\r\n", "Ąą\r\n", "¡±\r\n"),
    (28595, "ISO-8859-5", b"\xb0\xd0\r\n", "Аа\r\n", "°Ð\r\n"),
    (28596, "ISO-8859-6", b"\xc7\xe1\r\n", "اف\r\n", "Çá\r\n"),
    (28597, "ISO-8859-7", b"\xc1\xe1\r\n", "Αα\r\n", "Áá\r\n"),
    (28598, "ISO-8859-8", b"\xe0\xfa\r\n", "את\r\n", "àú\r\n"),
    (28599, "ISO-8859-9", b"\xd0\xfd\r\n", "Ğı\r\n", "Ðý\r\n"),
    (28600, "ISO-8859-10", b"\xa1\xb1\r\n", "Ąą\r\n", "¡±\r\n"),
    (28603, "ISO-8859-13", b"\xc0\xe0\r\n", "Ąą\r\n", "Àà\r\n"),
    (28604, "ISO-8859-14", b"\xa1\xa2\r\n", "Ḃḃ\r\n", "¡¢\r\n"),
    (28606, "ISO-8859-16", b"\xa1\xa2\r\n", "Ąą\r\n", "¡¢\r\n"),
    (38596, "ISO-8859-6-I", b"\xc7\xe1\r\n", "اف\r\n", "Çá\r\n"),
    (38598, "ISO-8859-8-I", b"\xe0\xfa\r\n", "את\r\n", "àú\r\n"),
    (20866, "koi8-r", b"\xf0\xd2\r\n", "Пр\r\n", "ðÒ\r\n"),
    (21866, "koi8-u", b"\xa4\xb4\r\n", "єЄ\r\n", "¤´\r\n"),
)


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--cmake-dir", required=True, type=Path)
    parser.add_argument("--evidence", required=True, type=Path)
    parser.add_argument("--group", required=True, type=int, choices=range(4))
    return parser.parse_args()


if __name__ == "__main__":
    args = arguments()
    lifecycle.CODECS = CODECS[args.group * 4 : (args.group + 1) * 4]
    lifecycle.run(args)
