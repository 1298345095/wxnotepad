"""Check the real /z /p PDF against the independently captured original fixture."""

import argparse
import re
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

from verify_print_pdfs import pdf_pages

EMPTY_GUTTER_BOUNDS_POINTS = (78, 59, 13, 11)
EMPTY_GUTTER_FONT_POINTS = 9
LINE_NUMBER_COLOR = "#2b91af"


def xml_pages(tool, path):
    return ET.fromstring(subprocess.check_output([tool, "-i", "-xml", "-stdout", "-zoom", "1", path]))


def check_empty(tool, path):
    tree = xml_pages(tool, path)
    assert len(tree.findall("page")) == 1, "a successfully read empty document prints one page"
    nodes = tree.findall(".//text")
    if nodes:
        # This fixture keeps the default line-number margin, 100% zoom and
        # 20 mm margins. Its empty first line still draws the blue gutter 1.
        # Match that identified decoration, never arbitrary numeric body text.
        assert len(nodes) == 1, "the empty target has only its configured line-number gutter"
        node = nodes[0]
        assert "".join(node.itertext()).strip() == "1", "the empty target has no substituted text"
        bounds = tuple(int(node.attrib[key]) for key in ("left", "top", "width", "height"))
        assert bounds == EMPTY_GUTTER_BOUNDS_POINTS, "the only text is in the configured line-number gutter"
        font = tree.find(f'.//fontspec[@id="{node.attrib["font"]}"]')
        assert font is not None, "the gutter has an identified font"
        assert int(font.attrib["size"]) == EMPTY_GUTTER_FONT_POINTS, "the gutter retains its configured font size"
        assert font.attrib["color"].lower() == LINE_NUMBER_COLOR, "the gutter retains its configured line-number color"
    print("PASS: the actual empty input produces one page with no body text (only the configured gutter 1)")


def check_profile(pdftotext, pdftohtml, path, reference):
    pages = pdf_pages(pdftotext, path)
    body = []
    for index, page in enumerate(pages, 1):
        assert "profile encoding.txt" in page and f"Page {index}" in page, (index, page)
        for line in page.splitlines():
            line = line.strip()
            if not line or line.isdecimal() or line == "profile encoding.txt" or re.fullmatch(r"Page\s+\d+", line):
                continue
            body.append(re.sub(r"^\d+\s+(?=A381-LINE-)", "", line))
    assert body == [f"A381-LINE-{line:04d} café source-encoding sentinel" for line in range(1, 241)], body
    baseline = pdf_pages(pdftotext, reference)
    assert len(pages) > len(baseline), "125 percent print zoom and enabled decorations retain full pagination"
    tree = xml_pages(pdftohtml, path)
    old = xml_pages(pdftohtml, reference)

    def label(document):
        node = next(item for item in document.findall(".//text") if "A381-LINE-0001" in "".join(item.itertext()))
        font = document.find(f'.//fontspec[@id="{node.attrib["font"]}"]')
        return int(node.attrib["left"]), int(font.attrib["size"])

    left, size = label(tree)
    old_left, old_size = label(old)
    assert size > old_size, "the stored print zoom increases actual PDF body font size"
    assert left < old_left, "the smaller stored left margin moves the actual body left"
    assert all(font.attrib["color"].lower() == "#000000" for font in tree.findall(".//fontspec")), (
        "Black on white removes body and line-number colors"
    )
    print(f"PASS: CP1252 café text, header/footer, {len(pages)} ordered pages, zoom, margins and Black on white")


def check(pdftotext, path):
    pages = pdf_pages(pdftotext, path)
    body = [
        re.sub(r"^\d+\s+(?=A381-LINE-)", "", line.strip())
        for page in pages
        for line in page.splitlines()
        if line.strip() and not line.strip().isdecimal()
    ]
    assert body == [f"A381-LINE-{line:04d} alpha page-order sentinel" for line in range(1, 241)], (
        "printed body must equal the requested disk fixture, without clipboard or dirty-window text",
        body,
    )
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
    parser.add_argument("--pdftohtml", default="pdftohtml")
    parser.add_argument("--empty", action="store_true")
    parser.add_argument("--profile", action="store_true")
    parser.add_argument("--reference", type=Path)
    args = parser.parse_args()
    if args.empty:
        check_empty(args.pdftohtml, args.pdf)
    elif args.profile:
        if args.reference is None:
            parser.error("--profile requires the independently captured 100 percent --reference PDF")
        check_profile(args.pdftotext, args.pdftohtml, args.pdf, args.reference)
    else:
        check(args.pdftotext, args.pdf)


if __name__ == "__main__":
    main()
