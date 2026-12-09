"""Check the public shared import CLI against pinned configuration scheme literals."""

from support.scheme_import import import_schemes, source_argument

headers = import_schemes(source_argument(__doc__), "TOML", "YAML", "CMake")
# Literal facts from original stlTOML/YAML/CMake.cpp, independent of extraction.
assert '"pylintrc"' in headers["toml"]
assert "tomlOriginal = {11, 2, 2," in headers["toml"]
assert "SCE_TOML_TABLE, 0x000000, 0xFFC040, true, false, true" in headers["toml"]
assert "yamlOriginal = {59, 2, 2," in headers["yaml"]
assert '"clang-format"' in headers["yaml"] and '"clangd"' in headers["yaml"]
assert "SCE_YAML_DOCUMENT, 0x000000, 0xFFC040, true, false, true" in headers["yaml"]
assert 'cmakeKeywords[6] ? cmakeKeywords[6] : "", 4U << 8U' in headers["cmake"]
assert 'cmakeKeywords[7] ? cmakeKeywords[7] : "", 4U << 8U' in headers["cmake"]
assert "cmakeOriginal = {1152, 4, 4," in headers["cmake"]
assert '"ctest"' in headers["cmake"] and "target_link_libraries(" in headers["cmake"]
print("PASS: shared import CLI preserves TOML/YAML/CMake literal styles, flags, defaults and extensions")
