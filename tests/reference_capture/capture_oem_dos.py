"""Capture sixteen remaining OEM/DOS Open and Save bytes from an owned original application."""

from capture_remaining_windows import main

PAGES = (850, 858, 852, 720, 864, 775, 855, 866, 863, 737, 869, 862, 861, 865, 860, 857)
ALIASES = tuple(f"cp{page}" for page in PAGES)

if __name__ == "__main__":
    main(PAGES, ALIASES)
