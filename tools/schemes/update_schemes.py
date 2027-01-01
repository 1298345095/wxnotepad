"""Import full original scheme tables from the pinned Notepad4 revision (offline)."""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tools.schemes.scheme_data import generate_scheme, original_lexer, read_pinned  # noqa: E402 -- Initialize repo root first.

# Explicit symbol/file aliases reflect the original source, not separate parsers.
SCHEMES = {
    "Rust": "Rust",
    "Go": "Go",
    "Lua": "Lua",
    "CPP": "CPP",
    "Python": "Python",
    "Bash": "Bash",
    "JavaScript": "JS",
    "TypeScript": "TS",
    "JSON": "JSON",
    "HTML": "HTML",
    "XML": "XML",
    "CSS": "CSS",
    "VBS": "VBS",
    "PHP": "PHP",
    "TOML": "TOML",
    "YAML": "YAML",
    "CMake": "CMake",
    "Markdown": "Markdown",
    "SQL": "SQL",
    "Java": "Java",
    "CSharp": "CSharp",
    "Kotlin": "Kotlin",
    "Batch": "Batch",
    "PowerShell": "PS1",
    "AutoHotkey": "AHK",
    "INI": "INI",
    "Make": "MAK",
    "Diff": "Diff",
    "Ruby": "Ruby",
    "Perl": "Perl",
    "Tcl": "Tcl",
    "CSV": "CSV",
    "Swift": "Swift",
    "Zig": "Zig",
    "SecondText": "SecondText",
    "ABAQUS": "ABAQUS",
    "ActionScript": "AS",
    "Smali": "Smail",
    "ANSI": "ANSI",
    "APDL": "APDL",
    "Asm": "ASM",
    "Asymptote": "ASY",
    "AutoIt3": "AU3",
    "AviSynth": "AVS",
    "Awk": "Awk",
    "Blockdiag": "diag",
    "Cangjie": "Cangjie",
    "CIL": "CIL",
    "CoffeeScript": "CoffeeScript",
    "Config": "Config",
    "D": "D",
    "Dart": "Dart",
    "Elixir": "Elixir",
    "Erlang": "Erlang",
    "FSharp": "FSharp",
    "Fortran": "Fortran",
    "GN": "GN",
    "Gradle": "Gradle",
    "GraphViz": "Dot",
    "Groovy": "Groovy",
    "Haskell": "Haskell",
    "Haxe": "Haxe",
    "Inno": "INNO",
    "Jamfile": "Jam",
    "Julia": "Julia",
    "LaTeX": "TEX",
    "Lisp": "LISP",
    "LLVM": "LLVM",
    "Mathematica": "Mathematica",
    "Matlab": "Matlab",
    "Nim": "Nim",
    "Nsis": "NSIS",
    "OCaml": "OCaml",
    "Pascal": "Pascal",
    "PowerBuilder": "PB",
    "R": "R",
    "Rebol": "Rebol",
    "Resource": "RC",
    "SAS": "SAS",
    "Scala": "Scala",
    "Texinfo": "TEXI",
    "Typst": "Typst",
    "Verilog": "Verilog",
    "VHDL": "VHDL",
    "Vim": "VIM",
    "VB": "VB",
    "WASM": "WASM",
    "WinHex": "WinHex",
    "Text": "Text",
}
SOURCE_FILES = {
    "INI": "Default",
    "Diff": "Default",
    "CSV": "Default",
    "Config": "Default",
    "Text": "Default",
    "SecondText": "Default",
    "ANSI": "Default",
}


def main(schemes=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, default=ROOT / "src/syntax/generated")
    parser.add_argument("--schemes", nargs="+", choices=SCHEMES, default=schemes or list(SCHEMES))
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    for filename in args.schemes:
        source_file = SOURCE_FILES.get(filename, filename)
        data = read_pinned(args.source, f"src/EditLexers/stl{source_file}.cpp")
        # Resource identities belong to the original catalog record, never enum order.
        identity = re.search(rb"\bNP2LEX_\w+", original_lexer(data, SCHEMES[filename]).encode())
        scheme_id = None
        if identity:
            resources = read_pinned(args.source, "src/EditLexer.h")
            ids = {key: int(value) for key, value in re.findall(rb"#define\s+(NP2LEX_\w+)\s+(\d+)", resources)}
            scheme_id = ids[identity[0]] - ids[b"NP2LEX_TEXTFILE"]
        name = filename.lower()
        output = generate_scheme(
            data,
            source_file,
            SCHEMES[filename],
            name,
            include_extensions=filename not in {"CPP", "Python", "JSON", "Bash"},
            scheme_id=scheme_id,
        )
        (args.output_dir / f"{name}_scheme_data.h").write_text(output, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
