"""Observe original Macintosh CJK loss confirmation and cancellation."""

from capture_mac_cjk import PAGES
from capture_remaining_windows import main

if __name__ == "__main__":
    main(tuple(page for page, _ in PAGES), tuple(alias for _, alias in PAGES), default_encoding=1252)
