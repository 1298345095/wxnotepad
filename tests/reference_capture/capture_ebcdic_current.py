"""Capture original EBCDIC source/current handoffs through F9 and New Window."""

from capture_remaining_windows_current import main

# Original all-256 observations specify these independent repertoire samples.
SAMPLES = (
    (37, b"\xc1\x9f", "A¤"),
    (1140, b"\xc1\x9f", "A€"),
    (500, b"\xc1\x9f", "A¤"),
    (870, b"\xc1\x9f", "A¤"),
    (875, b"\xc1\x9f", "Aμ"),
    (1026, b"\xc1\x9f", "A¤"),
)
ALIASES = ("cp037", "ibm1140", "cp500", "cp870", "cp875", "cp1026")
CATALOG_START = 78

if __name__ == "__main__":
    main(
        tuple(
            (page, alias, legacy + b"\x0d\x25", text + "\r\n", index)
            for index, ((page, legacy, text), alias) in enumerate(zip(SAMPLES, ALIASES, strict=True), CATALOG_START)
        ),
        desktop_prefix="ebcdic-current-",
        assert_source_text=True,
    )
