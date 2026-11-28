"""Check reproducible Swift/Zig imports against pinned original literals."""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--source", required=True)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as directory:
    subprocess.run(
        [
            sys.executable,
            str(root / "tools/update_schemes.py"),
            "--source",
            args.source,
            "--output-dir",
            directory,
            "--schemes",
            "Swift",
            "Zig",
        ],
        check=True,
    )
    for name, title, identity, attributes, flags, styles in [
        (
            "swift",
            "Swift Source",
            75,
            384,
            {0: 2, 1: 10, 2: 10, 3: 2, 4: 2, 5: 2, 6: 2, 7: 4},
            ["SCE_SWIFT_TRIPLE_STRING_ED", "SCE_SWIFT_REGEX_ED", "SCE_SWIFT_OPERATOR_PF"],
        ),
        (
            "zig",
            "Zig Source",
            82,
            8,
            {0: 2, 1: 2, 2: 4, 3: 4},
            ["SCE_ZIG_COMMENTLINETOP", "SCE_ZIG_MULTISTRING", "SCE_ZIG_FORMAT_SPECIFIER", "SCE_ZIG_PLACEHOLDER"],
        ),
    ]:
        content = (Path(directory) / f"{name}_scheme_data.h").read_text(encoding="utf-8")
        assert f'{name}SettingsSection = "{title}"' in content
        assert f'"{name}"' in content
        assert f"{name}Original = {{{attributes}, 4, 4," in content
        assert next(
            line for line in content.splitlines() if line.startswith(f"constexpr SyntaxOriginalMetadata {name}Original")
        ).endswith(f", {identity}}};")
        for index, flag in flags.items():
            assert f'{name}Keywords[{index}] ? {name}Keywords[{index}] : "", {flag}U << 8U' in content
        for style in styles:
            assert style in content
        assert content == (root / f"src/syntax/generated/{name}_scheme_data.h").read_text(encoding="utf-8")
with tempfile.TemporaryDirectory() as directory:
    subprocess.run(
        [sys.executable, str(root / "tools/style_profiles.py"), "--source", args.source, "--output-root", directory],
        check=True,
    )
    for relative in [
        "src/syntax/generated/style_profiles.h",
        "resources/Notepad4 DarkTheme.ini-default",
        "resources/Notepad4 DarkTheme.NOTICE.txt",
    ]:
        assert (Path(directory) / relative).read_bytes() == (root / relative).read_bytes(), relative
    profiles = (Path(directory) / "src/syntax/generated/style_profiles.h").read_text(encoding="utf-8")
    assert '"Swift Source", swiftProfileStyles' in profiles
    assert '"Zig Source", zigProfileStyles' in profiles
print("PASS: reproducible full Swift/Zig keyword/style/metadata tables and original identities")
