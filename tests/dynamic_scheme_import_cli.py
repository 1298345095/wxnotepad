"""Check the shared importer against pinned Ruby/Perl/Tcl facts."""

from support.scheme_import import import_schemes, source_argument

headers = import_schemes(source_argument(__doc__), "Ruby", "Perl", "Tcl")
for name, title, extensions, identity, flags, styles in [
    (
        "ruby",
        "Ruby Script",
        ["rb", "ruby", "rbw", "rake", "rjs", "gemspec", "podspec", "rbs", "cr"],
        33,
        {0: 2, 1: 10, 2: 10, 3: 2, 4: 12, 5: 2, 6: 2, 7: 2, 8: 4},
        ["SCE_RB_POD", "SCE_RB_DATASECTION", "SCE_RB_STRING_QQ"],
    ),
    (
        "perl",
        "Perl Script",
        ["pl", "pm", "cgi", "pod", "plx", "stp"],
        31,
        {0: 2, 1: 10, 2: 4},
        ["SCE_PL_POD", "SCE_PL_DATASECTION", "SCE_PL_REGSUBST"],
    ),
    (
        "tcl",
        "Tcl Script",
        ["tcl", "itcl", "tm"],
        35,
        {0: 0, 1: 0, 2: 0},
        ["SCE_TCL_SUBSTITUTION", "SCE_TCL_SUB_BRACE", "SCE_TCL_IN_QUOTE"],
    ),
]:
    content = headers[name]
    assert f'{name}SettingsSection = "{title}"' in content
    for extension in extensions:
        assert f'"{extension}"' in content
    for index, attributes in flags.items():
        assert f'{name}Keywords[{index}] ? {name}Keywords[{index}] : "", {attributes}U << 8U' in content
    for style in styles:
        assert style in content
    metadata = next(
        line for line in content.splitlines() if line.startswith(f"constexpr SyntaxOriginalMetadata {name}Original")
    )
    assert metadata.endswith(f", {identity}}};")
    if name == "perl":
        assert "SCE_PL_PUNCTUATION" not in content, "commented original styles are not active styles"
print("PASS: reproducible original Ruby/Perl/Tcl tables, metadata and identities")
