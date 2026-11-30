"""Capture all six EBCDIC byte repertoires and loss decisions from pinned Notepad4."""

from capture_remaining_windows import main

PAGES = (37, 1140, 500, 870, 875, 1026)
ALIASES = ("cp037", "ibm1140", "cp500", "cp870", "cp875", "cp1026")

if __name__ == "__main__":
    main(PAGES, ALIASES)
