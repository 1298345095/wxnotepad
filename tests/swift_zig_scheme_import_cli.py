"""Check reproducible Swift/Zig imports against pinned original literals."""

import subprocess
import sys
import tempfile
from pathlib import Path

from support.scheme_import import ROOT, import_schemes, source_argument

source = source_argument(__doc__)
headers = import_schemes(source, "Swift", "Zig")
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
    content = headers[name]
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
with tempfile.TemporaryDirectory() as directory:
    subprocess.run(
        [sys.executable, str(ROOT / "tools/schemes/style_profiles.py"), "--source", source, "--output-root", directory],
        check=True,
    )
    for relative in [
        "src/syntax/generated/style_profiles.h",
        "resources/wxnotepad DarkTheme.ini-default",
        "resources/wxnotepad DarkTheme.NOTICE.txt",
    ]:
        assert (Path(directory) / relative).read_bytes() == (ROOT / relative).read_bytes(), relative
    profiles = (Path(directory) / "src/syntax/generated/style_profiles.h").read_text(encoding="utf-8")
    assert '"Swift Source", swiftProfileStyles' in profiles
    assert '"Zig Source", zigProfileStyles' in profiles
print("PASS: reproducible full Swift/Zig keyword/style/metadata tables and original identities")
