"""Capture all bytes, loss acceptance/cancel and declarations for original available ISO/KOI8 pages.

The four explicitly approved extensions have independent standard fixtures;
see tests/fixtures/encoding_315/README.md.
"""

from capture_remaining_windows import main

PAGES = (28592, 28593, 28594, 28595, 28596, 28597, 28598, 28599, 28603, 38598, 20866, 21866)
ALIASES = tuple(f"iso8859{page - 28590}" for page in PAGES[:8]) + ("iso885913", "logical", "koi8r", "koi8u")

if __name__ == "__main__":
    main(PAGES, ALIASES, default_encoding=1252)
