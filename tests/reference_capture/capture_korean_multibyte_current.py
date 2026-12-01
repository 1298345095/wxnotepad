"""Capture original EUC-KR/Johab F9 source/current handoffs through real New Window."""

from capture_remaining_windows_current import main

SAMPLES = (
    (51949, "euc-kr", b"\xb0\xa1\xf9\xd3\r\n", "가漢\r\n", 42),
    (1361, "johab", b"\x88\x61\xf7\xd3\r\n", "가漢\r\n", 41),
)

if __name__ == "__main__":
    main(SAMPLES, desktop_prefix="korean-multibyte-current-", assert_source_text=True)
