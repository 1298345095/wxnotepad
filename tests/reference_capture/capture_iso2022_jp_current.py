"""Observe original ISO-2022-JP source/current New Window handoffs."""

from capture_remaining_windows_current import main

if __name__ == "__main__":
    main(
        (
            (50220, "iso2022jp", bytes.fromhex("1b2442467c4b5c252b1b28420d0a"), "日本カ\r\n", 85),
            (50221, "csiso2022jp", bytes.fromhex("1b2442467c4b5c1b2849361b28420d0a"), "日本ｶ\r\n", 86),
            (50222, "iso2022jpsio", bytes.fromhex("1b2442467c4b5c1b284a0e361b28420d0a"), "日本ｶ\r\n", 87),
        ),
        desktop_prefix="iso2022-jp-current-",
        assert_source_text=True,
    )
