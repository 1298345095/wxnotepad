# Test Suite

Native GUI, encoding, search, syntax, process-lifecycle, Python tooling, and headless fuzz tests for `wxnotepad`.
CTest registrations live in [cmake/Tests.cmake](../cmake/Tests.cmake) and `cmake/tests/` (see [cmake/README.md](../cmake/README.md)).

## Top-level categories

Top-level files under `tests/` follow four naming conventions:

| Pattern | Purpose | How it runs |
| --- | --- | --- |
| `*.cpp` + `*.h` | Native C++23 editor/GUI test executables (most use an isolated `wxIMPLEMENT_APP` process) and shared test helpers/frozen reference headers. | Registered in `cmake/tests/*.cmake` and run via `ctest`. |
| `*_process.py` (and scenario drivers) | End-to-end process tests driving `wxnotepad` or helper executables (settings lifecycle, localization, window routing, encoding round-trips, X11/Wayland/Win32 behavior). | Invoked by `ctest` with built executable paths. |
| `test_*.py` | Standard-library `unittest` suites covering CI scripts, build/localization tooling, scheme generators, and runtime helpers. | `python -m unittest discover -s tests -p "test_*.py" -v` |
| `*_import_cli.py` | Offline reproducibility checks running `tools/schemes/update_schemes.py` against the pinned upstream Notepad4 Git repo. | Run in CI against `.ci/build/upstream` (`--source <notepad4>`). |

Top-level `.tsv` and `.json` files are frozen Notepad4 reference tables used by earlier tests; place newly added reference tables in `tests/data/` and binary/byte fixtures in `tests/fixtures/`.

## Subdirectories

| Directory | Responsibility |
| --- | --- |
| `support/` | Shared Python helpers (`app_package.py`, `observed_app.py`, `package_processes.py`, `scheme_import.py`) and `test_observed_app.py`. Put new reusable Python test helpers here. |
| `data/` | Frozen TSV/JSON reference tables (schemes, operations, styles, word wrap, folding, etc.). |
| `fixtures/` | Binary/byte-level encoding, large-file, JavaScript, and file-variable fixture sets. |
| `cjk_codecs/` | CJK Shift-JIS/CP949 regression source (`japanese_korean_encoding.cpp`) and `fixtures/cp932_cp949/`. |
| `fuzz/` | Headless Clang/libFuzzer targets (`fuzz_subjects`), corpus seeds, and `run.py` replay runner (see [docs/fuzzing.md](../docs/fuzzing.md)). |
| `reference_capture/` | Windows-only scripts that drive the pinned original Notepad4 executable or Win32 NLS APIs to capture reference data (see [reference_capture/README.md](reference_capture/README.md)). |
| `native_original_reference/` | Standalone CMake project for building the Windows reference viewport/selection helper binary used during original-behavior comparisons. |

## Manual / isolated-VM probes

A few scripts are intentionally excluded from unattended CTest runs because they require an isolated Windows VM, elevation/UAC checks, or physical display-removal scenarios:

- `run_admin_failure.cpp` / `run_admin_failure_process.py` — elevation save-failure probe (could trigger UAC if broken).
- `system_integration_mru_process.py` — elevated VM Windows Recent Items / Jump List probe.
- `file_favorites_installed_vm.ps1` / `file_favorites_installed_windows.py` — installed-mode VM probe.
- `window_position_removal.py` — manual monitor-removal comparison helper.
- `open_target_explorer*.ps1` / `open_target_request.ps1` — Windows Explorer open-target helpers.

## Running locally

- **Python unit tests:** `python -X utf8 -m unittest discover -s tests -p "test_*.py" -v`
- **Targeted CTest regex:** `ctest --test-dir build/native -C Release -R "<regex>" --output-on-failure`
- **Full Windows regression runner:** `python -X utf8 .github/scripts/ci.py test --backend windows --cmake-dir build/native --report-dir .ci/reports/local-run`
- **Structural & formatting checks:** `python -X utf8 .github/scripts/checks.py rules`, `ruff check tests`, `ruff format --check tests`
