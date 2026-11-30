"""Capture original OEM/DOS source/current handoffs through F9 and New Window."""

from capture_remaining_windows_current import main

# Original all-256 observations specify these independent repertoire samples.
SAMPLES = (
    (850, b"\x80\x82", "Çé"),
    (858, b"\x80\x82", "Çé"),
    (852, b"\x80\x82", "Çé"),
    (720, b"\xa0\xa1", "بة"),
    (864, b"\xc7\xc8", "ﺍﺑ"),
    (775, b"\x80\x82", "Ćé"),
    (855, b"\x80\x82", "ђѓ"),
    (866, b"\x80\x82", "АВ"),
    (863, b"\x80\x82", "Çé"),
    (737, b"\x80\x82", "ΑΓ"),
    (869, b"\x86\x9b", "Άά"),
    (862, b"\x80\x82", "אג"),
    (861, b"\x80\x82", "Çé"),
    (865, b"\x80\x82", "Çé"),
    (860, b"\x80\x82", "Çé"),
    (857, b"\x80\x82", "Çé"),
)


CATALOG_START = 46

if __name__ == "__main__":
    main(
        tuple(
            (page, f"cp{page}", legacy + b"\r\n", text + "\r\n", index)
            for index, (page, legacy, text) in enumerate(SAMPLES, CATALOG_START)
        ),
        desktop_prefix="oem-dos-current-",
        assert_source_text=True,
    )
