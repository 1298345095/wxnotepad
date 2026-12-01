"""Capture original Korean/Chinese ISO-2022 source/current New Window handoffs."""

from capture_remaining_windows_current import main

if __name__ == "__main__":
    main(
        (
            (50225, "iso2022kr", bytes.fromhex("1b2429430e3021332a0f410d0a"), "가나A\r\n", 88),
            (50227, "xcp50227", bytes.fromhex("1b2429410e56504e440f410d0a"), "中文A\r\n", 89),
            (50229, "iso2022cn", bytes.fromhex("1b2429470e44211b242a4821260f410d0a"), "一万A\r\n", 90),
        ),
        desktop_prefix="iso2022-kr-cn-current-",
        assert_source_text=True,
    )
