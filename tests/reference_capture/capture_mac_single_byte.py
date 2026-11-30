"""Capture twelve Macintosh single-byte Open and Save mappings from the pinned original."""

from capture_remaining_windows import main

PAGES = (10000, 10029, 10004, 10082, 10007, 10006, 10005, 10079, 10021, 10081, 10010, 10017)
ALIASES = (
    "Macintosh",
    "x-mac-ce",
    "x-mac-arabic",
    "x-mac-croatian",
    "x-mac-cyrillic",
    "x-mac-greek",
    "x-mac-hebrew",
    "x-mac-icelandic",
    "x-mac-thai",
    "x-mac-turkish",
    "x-mac-romanian",
    "x-mac-ukrainian",
)

if __name__ == "__main__":
    main(PAGES, ALIASES)
