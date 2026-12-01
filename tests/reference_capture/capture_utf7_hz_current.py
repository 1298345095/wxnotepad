"""Capture original UTF-7/HZ F9 and New Window source/current identities."""

from capture_remaining_windows_current import main

SAMPLES = (
    (65000, "utf7", b"+Ti1lhw-\r\n", "中文\r\n", 8),
    (52936, "hz", b"~{VPND~}\r\n", "中文\r\n", 85),
)

if __name__ == "__main__":
    main(SAMPLES, desktop_prefix="utf7-hz-current-", assert_source_text=True)
