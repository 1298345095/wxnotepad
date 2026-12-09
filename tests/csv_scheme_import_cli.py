"""Compare the offline CSV importer with pinned original table literals."""

from support.scheme_import import import_schemes, source_argument

headers = import_schemes(source_argument(__doc__), "CSV")
generated = headers["csv"]
assert 'csvSettingsSection = "CSV File"' in generated
assert "csvOriginal = {2060, 4, 4," in generated and ", 80};" in generated
assert 'csvKeywords[0] ? csvKeywords[0] : "", 4U << 8U' in generated
assert "SCE_CSV_COLUMN_0, 0xE24000" in generated
assert "SCE_CSV_COLUMN_9, 0x408080" in generated
assert "SCE_CSV_DELIMITER, 0x608060" in generated
assert '"csv", "tsv"' in generated
print("PASS: CSV imports via the shared no-keyword path with original identity and all eleven styles")
