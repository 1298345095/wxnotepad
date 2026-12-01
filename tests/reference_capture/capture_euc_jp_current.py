"""Capture original CP20932 source/current handoffs through F9 and New Window."""

from capture_remaining_windows_current import main

if __name__ == "__main__":
    main(
        ((20932, "euc-jp", b"\xc6\xfc\xcb\xdc\x8e\xb6\r\n", "日本ｶ\r\n", 40),),
        desktop_prefix="euc-jp-current-",
        assert_source_text=True,
    )
