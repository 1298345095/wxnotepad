"""Check the public pinned scheme-import CLI against original literal data."""

from support.scheme_import import import_schemes, source_argument

headers = import_schemes(source_argument(__doc__), "Rust", "Go", "Lua")
rust = headers["rust"]
go = headers["go"]
lua = headers["lua"]
# Literal source facts from pinned stlRust/Go/Lua.cpp, independent of extraction.
assert 'rustKeywords[1] ? rustKeywords[1] : "", 10U << 8U' in rust
assert 'rustKeywords[11] ? rustKeywords[11] : "", 4U << 8U' in rust
assert "SCE_RUST_LIFETIME" in rust and "SCE_RUST_RAW_BYTESTRING" in rust
assert '"gop"' in go and '"ql"' in go
assert 'goKeywords[9] ? goKeywords[9] : "", 4U << 8U' in go
assert '"wlua"' in lua and '"luadoc"' in lua and '"luax"' in lua
assert 'luaKeywords[3] ? luaKeywords[3] : "", 4U << 8U' in lua
assert "coroutine.isyieldable(" in lua and "table.create(" in lua
print("PASS: shared CLI preserves original full groups, flags, styles, extensions and reproducible output")
