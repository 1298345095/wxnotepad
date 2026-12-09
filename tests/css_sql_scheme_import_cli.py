"""Exercise the shared importer against independent pinned CSS/SQL source facts."""

from support.scheme_import import import_schemes, source_argument

headers = import_schemes(source_argument(__doc__), "CSS", "SQL")
css = headers["css"]
sql = headers["sql"]
assert '"wxss"' in css and '"hss"' in css
assert 'cssKeywords[5] ? cssKeywords[5] : "", 4U << 8U' in css
assert "SCE_CSS_OPERATOR2" in css and "SCE_CSS_VARIABLE" in css
assert "SCE_CSS_URL, 27};" in css
assert '"mysql"' in sql and '"hsql"' in sql
assert 'sqlKeywords[3] ? sqlKeywords[3] : "", 4U << 8U' in sql
assert "SCE_SQL_QOPERATOR" in sql and "SCE_SQL_USER1" in sql
assert "SCE_SQL_BIT, 28};" in sql
print("PASS: pinned CSS/SQL full groups, attributes, styles and reproducible shared imports")
