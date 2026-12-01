"""Observe original Mac CJK source/current handoffs using F9 and New Window."""

from capture_remaining_windows_current import main

SAMPLES = (
    (10008, "x-mac-chinesesimp", b"\xb0\xa1\xb0\xa2\r\n", "啊阿\r\n", 65),
    (10002, "x-mac-chinesetrad", b"\xa4\xa2\xa4\xa3\r\n", "丐不\r\n", 66),
    (10001, "x-mac-japanese", b"\x82\xa0\x82\xa2\r\n", "あい\r\n", 72),
    (10003, "x-mac-korean", b"\xb0\xa1\xb0\xa2\r\n", "가각\r\n", 73),
)

if __name__ == "__main__":
    main(SAMPLES, desktop_prefix="mac-cjk-current-", assert_source_text=True)
