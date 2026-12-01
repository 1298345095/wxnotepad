"""Observe original Chinese CNS source/current handoffs using F9 and New Window."""

import sys

from capture_remaining_windows_current import main

SAMPLES = ((20000, "x-Chinese-CNS", bytes.fromhex("c4a1c4a30d0a"), bytes.fromhex("e4b880e4b8810d0a").decode(), 91),)
SOURCE_SAMPLES = (
    (20000, "x-Chinese-CNS", bytes.fromhex("c4a1c4a3a1210d0a"), bytes.fromhex("e4b880e4b881e4b9820d0a").decode(), 91),
)

if __name__ == "__main__":
    samples = SOURCE_SAMPLES if "--source-sample" in sys.argv[3:] else SAMPLES
    main(samples, desktop_prefix="chinese-cns-current-", assert_source_text=True)
