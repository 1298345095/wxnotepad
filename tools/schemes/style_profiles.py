"""Import original runtime style keys/defaults and the distributed dark profile."""

import argparse
import codecs
import hashlib
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tools.schemes import update_schemes  # noqa: E402 -- Initialize repo root first.
from tools.schemes.scheme_data import REVISION, original_scheme, provenance, read_pinned  # noqa: E402 -- Initialize repo root first.

GENERATOR_NAME = "style_profiles.py"


def style_records(text, symbol, names):
    style_symbol = "Text" if symbol == "SecondText" else symbol
    table = text.split(f"static const EDITSTYLE Styles_{style_symbol}[] = {{", 1)[1].split("};", 1)[0]
    table = re.sub(r"//[^\n]*", "", table)
    records = []
    for entry in re.finditer(r"EDITSTYLE_DEFAULT|\{([^{}]+)\}", table, re.DOTALL):
        if entry[0] == "EDITSTYLE_DEFAULT":
            records.append(("Default", "", ["STYLE_DEFAULT"]))
            continue
        line = entry[1]
        identity = re.search(r"NP2(?:StyleX|STYLEX)_(\w+)", line)
        if not identity:
            continue
        key = names[identity[1]]
        value = re.search(r'L"([^"\n]*)"', line)[1]
        ids = re.findall(r"\b(?:SCE_\w+|STYLE_\w+)\b", re.split(r"NP2(?:StyleX|STYLEX)_", line, maxsplit=1)[0])
        records.append((key, value, ids))
    return records


def generate(source):
    path = "src/EditLexers/EditStyleX.h"
    resources = read_pinned(source, path)
    names = dict(
        re.findall(r'#define NP2(?:StyleX|STYLEX)_(\w+)\s+EDITSTYLE_\w+\(\w+, L"([^"]+)"', resources.decode("utf-8"))
    )
    output = provenance(GENERATOR_NAME, path, resources) + ["// clang-format off"]
    schemes = []
    for filename, symbol in [("Default", "Global"), *update_schemes.SCHEMES.items()]:
        source_file = getattr(update_schemes, "SOURCE_FILES", {}).get(filename, filename)
        path = f"src/EditLexers/stl{source_file}.cpp"
        data = read_pinned(source, path)
        records = style_records(data.decode("utf-8"), symbol, names)
        if symbol != "Global":
            schemes.append((original_scheme(data, symbol)[-1], filename.lower()))
        output += provenance(GENERATOR_NAME, path, data)
        output += [f"constexpr StyleDefinition {filename.lower()}ProfileStyles[] = {{"]
        for key, value, ids in records:
            output += [
                "    {wxTRANSLATE("
                + json.dumps(key)
                + "), "
                + json.dumps(value)
                + ", {"
                + ", ".join(ids)
                + "}, "
                + str(len(ids))
                + "},"
            ]
        output += ["};"]
    output += ["constexpr StyleSchemeDefinition profileSchemes[] = {"]
    output += ["    {" + json.dumps(section) + ", " + name + "ProfileStyles}," for section, name in schemes]
    output += ["};"]
    data = read_pinned(source, "doc/Notepad4 DarkTheme.ini")
    output += provenance(GENERATOR_NAME, "doc/Notepad4 DarkTheme.ini", data)
    # Git stores UTF-8/LF; .gitattributes materializes UTF-16LE-BOM/CRLF.
    text = data.decode("utf-8").replace("\r\n", "\n")
    distributed = codecs.BOM_UTF16_LE + text.replace("\n", "\r\n").encode("utf-16le")
    output += ['constexpr const char DarkProfile[] = R"NP4(' + text + ')NP4";', "// clang-format on", ""]
    return "\n".join(output), distributed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output-root", type=Path, default=ROOT)
    args = parser.parse_args()
    output_root = args.output_root
    (output_root / "src/syntax/generated").mkdir(parents=True, exist_ok=True)
    header, dark = generate(args.source)
    (output_root / "src/syntax/generated/style_profiles.h").write_text(header, encoding="utf-8", newline="\n")
    (output_root / "resources").mkdir(exist_ok=True)
    (output_root / "resources/wxnotepad DarkTheme.ini-default").write_bytes(dark)
    (output_root / "resources/wxnotepad DarkTheme.NOTICE.txt").write_text(
        "Notepad4 dark style profile\n"
        "Source: https://github.com/zufuliu/notepad4\n"
        f"Revision: {REVISION}\n"
        "Original path: doc/Notepad4 DarkTheme.ini\n"
        f"Original SHA-256: {hashlib.sha256(dark).hexdigest()}\n"
        "The original UTF-16LE file is distributed without modification.\n"
        "Copyright and BSD 3-Clause license: licenses/Notepad4.txt.\n",
        encoding="utf-8",
        newline="\n",
    )


if __name__ == "__main__":
    main()
