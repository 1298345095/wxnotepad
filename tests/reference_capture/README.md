# Original reference fixture capture

These Windows-only test utilities drive the pinned original Notepad4 executable
at revision `89b8b36e0ee2c23f73be922315f17261ccfbbe1a` to collect independent
expected results for the application regression tests. They use Python's standard
library and Win32 APIs. Supply the original executable and an external evidence
output path as documented in the corresponding observation:

- [Block navigation](../../docs/observations/block-navigation.md)
- [Word, line and document-edge selection](../../docs/observations/selection-commands.md)
- [Automatic word completion](../../docs/observations/automatic-completion.md)
- [Automatic tag closure](../../docs/observations/auto-close-tags.md)
- [Caret appearance](../../docs/observations/caret-appearance.md)
- [Color CallTips](../../docs/observations/color-calltips.md)
- [Header insertion](../../docs/observations/header-insertion.md)
- [Markdown dialects](../../docs/observations/syntax-markdown.md)
- [Manual word completion](../../docs/observations/word-completion.md)
- [Selection preferences](../../docs/observations/selection-preferences.md)
- [Selection search and custom actions](../../docs/observations/selection-actions.md)
- [Search continuation](../../docs/observations/search-continuation.md)
- [Manual Save Backup](../../docs/observations/save-backup.md)
- [Fullwidth, halfwidth and Japanese kana](../../docs/observations/width-kana.md)
- [Word wrap settings and DPI](../../docs/observations/word-wrap-settings.md)
- [TOML/YAML/CMake schemes and operations](../../docs/observations/syntax-config-languages.md)

Raw captures belong in the external evidence directory. Reviewed reference data
belongs in `tests/`. Regenerate it deliberately when comparing original behavior.

Chinese conversion captures are documented in
[Chinese conversion rules and provenance](../../docs/chinese-conversion.md).
`capture_chinese_conversion.py` records separate original ELS and NLS fallback
selection/history states; `capture_chinese_files.py` records original mapped
bodies for independently encoded file-byte fixtures. `capture_chinese_api.py`
records the scalar Windows NLS data embedded by Linux.

All Windows-only Win32/NLS API capture utilities (`capture_*_api.py`,
`capture_column_wrap_digits.py`, `capture_custom_case.py`, `capture_sort_nls.py`),
original Notepad4 UI/fixture capture drivers (`original_windows.py`,
`capture_modify_number.py`, `capture_number_radix.py`, `capture_sort_fixtures.py`,
`capture_url_fixtures.py`, `capture_window_positions.py`, `csv_reference.py`),
and portable encoding-table generators (`generate_*_mappings.py`,
`prepare_utf7_hz_fixtures.py`) live together in this directory.

Sonar's existing `sonar.tests=tests` and `tests/**/*.py` inclusion classify these
utilities as test code. Application code and maintained production tools remain
subject to the existing 80% new-code coverage gate.
