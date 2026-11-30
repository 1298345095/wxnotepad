"""Capture original Macintosh current/source handoffs with F9 and New Window."""

from capture_mac_single_byte import ALIASES, PAGES
from capture_remaining_windows_current import main

SAMPLES = ("ÄÅ", "ÄĀ", "Ä ", "ÄÅ", "АБ", "Ä¹", "ÄÅ", "ÄÅ", "«»", "ÄÅ", "ÄÅ", "АБ")
CATALOG_INDICES = (62, 63, 64, 67, 68, 69, 70, 71, 74, 75, 76, 77)

if __name__ == "__main__":
    main(
        tuple(
            (page, alias, b"\x80\x81\r\n", text + "\r\n", index)
            for page, alias, text, index in zip(PAGES, ALIASES, SAMPLES, CATALOG_INDICES, strict=True)
        ),
        desktop_prefix="mac-single-byte-current-",
        assert_source_text=True,
    )
