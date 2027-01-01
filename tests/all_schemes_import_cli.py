"""Check every enabled pinned scheme reaches generated tables and linked original lexers."""

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from tools.schemes.scheme_data import REVISION, read_pinned  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    args = parser.parse_args()
    styles = read_pinned(args.source, "src/Styles.cpp").decode()
    enabled = re.findall(r"&([A-Za-z0-9_]+)", styles.split("static PEDITLEXER pLexArray[] = {", 1)[1].split("};", 1)[0])
    enabled.remove("lexGlobal")
    source_paths = subprocess.check_output(
        ["git", "-C", str(args.source), "ls-tree", "-r", "--name-only", REVISION, "src/EditLexers", "scintilla/lexers"],
        text=True,
    ).splitlines()
    records = {}
    for path in source_paths:
        if not path.startswith("src/EditLexers/stl") or not path.endswith(".cpp"):
            continue
        data = read_pinned(args.source, path).decode()
        for symbol, block in re.findall(r"EDITLEXER\s+(\w+)\s*=\s*\{(.*?)\n\};", data, re.S):
            records[symbol] = block
    catalog = (ROOT / "src/syntax/syntax_catalog.cpp").read_text()
    generated = "\n".join(p.read_text() for p in (ROOT / "src/syntax/generated").glob("*_scheme_data.h"))
    ids = dict(re.findall(r"#define\s+(NP2LEX_\w+)\s+(\d+)", read_pinned(args.source, "src/EditLexer.h").decode()))
    expected_ids = {int(ids[re.search(r"\bNP2LEX_\w+", records[s])[0]]) - int(ids["NP2LEX_TEXTFILE"]) for s in enabled}
    actual_ids = {
        int(m[1])
        for m in re.findall(r"constexpr SyntaxOriginalMetadata (\w+)Original = \{[^\n]*, (-?\d+)\};", generated)
        if m[0] + "Original" in catalog
    }
    assert actual_ids == expected_ids, (
        f"Missing enabled original identities: {sorted(expected_ids - actual_ids)}; extra: {sorted(actual_ids - expected_ids)}"
    )
    targets = (ROOT / "cmake/Targets.cmake").read_text()
    modules = read_pinned(args.source, "scintilla/lexlib/LexerModule.cxx").decode()
    patch = (ROOT / "patches/original-core.patch").read_text()
    assert "-const LexerModule * const lexerCatalogue[]" not in patch, (
        "Original complete lexer catalogue is still restricted"
    )
    lexer_sources = {
        path: read_pinned(args.source, path).decode()
        for path in source_paths
        if path.startswith("scintilla/lexers/Lex") and path.endswith(".cxx")
    }
    for module in re.findall(r"&lm\w+", modules.split("lexerCatalogue[] = {", 1)[1].split("};", 1)[0]):
        name = module[1:]
        matches = [path for path, data in lexer_sources.items() if re.search(r"LexerModule\s+" + name + r"\b", data)]
        assert len(matches) == 1, (name, matches)
        assert matches[0] in targets, f"Original lexer is not compiled: {matches[0]}"
    with tempfile.TemporaryDirectory() as directory:
        subprocess.run(
            [
                sys.executable,
                str(ROOT / "tools/schemes/update_schemes.py"),
                "--source",
                str(args.source),
                "--output-dir",
                directory,
            ],
            check=True,
        )
        for path in Path(directory).glob("*_scheme_data.h"):
            assert path.read_bytes() == (ROOT / "src/syntax/generated" / path.name).read_bytes(), path.name
    print(f"PASS: {len(enabled)} enabled original scheme identities, complete lexer linkage, reproducible import")


if __name__ == "__main__":
    main()
