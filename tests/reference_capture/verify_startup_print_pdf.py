"""Check the real /z /p PDF against the independently captured original fixture."""

import argparse
import re
from pathlib import Path

from verify_print_pdfs import pdf_pages


def check(pdftotext, path):
    pages = pdf_pages(pdftotext, path)
    markers = [
        [int(value) for value in re.findall(r"(?<!\w)A381-LINE-(\d{4}) alpha page-order sentinel", page)]
        for page in pages
    ]
    assert [value for page in markers for value in page] == list(range(1, 241)), (
        "startup printing must print every requested-file line once, in order",
        markers,
    )
    # Captured independently from pinned Notepad4 on the same virtual printer,
    # with PrintHeader=3, PrintFooter=1, PrintZoom=100 and default metric margins.
    assert [(page[0], page[-1]) for page in markers] == [
        (1, 49),
        (50, 98),
        (99, 147),
        (148, 196),
        (197, 240),
    ], "startup printing must retain the existing pagination"
    assert "B381-LINE-" not in "".join(pages), "startup printing must use the requested document"
    print("PASS: /z /p prints all 240 requested-file lines in five ordered pages")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("pdf", type=Path)
    parser.add_argument("--pdftotext", default="pdftotext")
    args = parser.parse_args()
    check(args.pdftotext, args.pdf)


if __name__ == "__main__":
    main()
