# CI and local checks

Workflow definitions live in `.github/workflows/`; tool settings live in `ruff.toml`, `.clang-format`, `.coveragerc`, and `sonar-project.properties`. Structural guardrails are enforced by `python -X utf8 .github/scripts/checks.py rules`.

## Local checks

Install pinned formatting and lint tools in a repository-local Python 3.14 virtual environment (use `python3` on Linux):

```text
python -m venv .ci/quality-venv
python -m pip install -r .github/requirements-quality.txt
```

Run checks from the repository root (pass `--help` to any script for flags):

```text
python -X utf8 .github/scripts/checks.py format
python -X utf8 .github/scripts/checks.py rules
ruff format --check .github/scripts tools tests
ruff check .github/scripts tools tests
python -m compileall -q .github/scripts tools tests
python -m unittest discover -s tests -p 'test_*.py' -v
actionlint
python3 .github/scripts/checks.py tidy --build-dir /path/to/native/cmake-build
```

Native test, probe, bundling, SDK, and size entry points:

```text
python -X utf8 .github/scripts/ci.py test --backend windows|x11|wayland --cmake-dir <build> --tests '<regex>' --report-dir <fresh-dir>
python -X utf8 .github/scripts/ci.py probe --report-dir <fresh-dir> --timeout 30 --runs 1 -- <executable> [args...]
python -X utf8 .github/scripts/ci.py bundle --cmake-dir <build> --executable <exe> --output-dir <out> --report-dir <reports>
python -X utf8 .github/scripts/check_sdk.py --cmake-dir <build> --artifact-dir <artifact> --output <report.json>
python -X utf8 .github/scripts/binary_size.py --artifact-dir <artifact> --source-root . --output <report.json>
```

Focused hosted investigations (keep investigation branches without a PR so pushes do not trigger PR workflows; focused success is not full-suite acceptance):

```text
python -X utf8 .github/scripts/windows_context_investigation.py plan|build|run --scenario <name> --cmake-dir <build> --report-dir <relative-dir>
gh workflow run windows-investigation.yml --ref <branch> -f scenario=<name> -f runs=<n>
gh workflow run json-investigation.yml --ref <branch>
```

## Operational and environment guardrails

- **Dependencies & builds:** Local vcpkg installs require `--overlay-ports=<repo>/.github/ports`. Normal Windows dev uses `x64-windows-static-md`. Enable `-DWXNOTEPAD_VERIFY_TRIMMED_SDK=ON` when validating a local overlay SDK. Use a fresh CMake build directory after changing MSVC output language, upgrading system Python, or switching coverage/IPO options. On Windows, `sccache` requires English MSVC message resources and ASCII checkout/dependency paths; keep local builds uncached by default.
- **Formatting commits:** Keep pure formatting/lint cleanup in separate commits from behavior changes. Formatting generator scripts must not alter generated source, catalogs, or reference data.
- **GitHub & SonarCloud setup:** GitHub Free allows 20 concurrent standard hosted jobs per account. SonarCloud requires Actions secret `SONAR_TOKEN` (Execute Analysis on `1298345095_wxnotepad`) with **Administration > Analysis Method > Automatic Analysis** turned off. Keep UTF-8 configured and do not exclude source files to suppress unexplained encoding warnings.
- **Windows path fixtures:** Document Open expands Windows 8.3 temp aliases (e.g., `RUNNER~1`). When comparing paths against loaded documents, use `TestFiles::TemporaryRoot` / `TestFiles::Filename` (`tests/file_helpers.h`) in C++ and `Path(temporary).resolve()` in Python rather than raw `wxFileName::CreateTempFileName`.
- **Linux local test overrides:** Point local extracted test-only packages with `WXNOTEPAD_THUNAR`, `WXNOTEPAD_THUNAR_PREFIX`, `WXNOTEPAD_KDE_PREFIX`, and `WXNOTEPAD_PICOM`; set `WXNOTEPAD_NATIVE_KEY_DELAY_MS=40` to stress Wayland key-up ordering.
- **Windows VM-only manual probes (kept outside unattended CTest):**
  - `tests/run_admin_failure_process.py` (`save-failure`, `missing-executable`) from a medium-token interactive VM. Real UAC consent/rejection requires a human secure-desktop step.
  - `tests/system_integration_mru_process.py` (`WXNOTEPAD_INTEGRATION_TEST_VM=1`, elevated VM); snapshot and restore app registration and owned shortcuts around each case.
  - `tests/startup_printing_process.py` (`WXNOTEPAD_STARTUP_PRINT_TEST_VM=1`, Microsoft Print to PDF default queue) + `tests/reference_capture/verify_startup_print_pdf.py`; preserve and restore default-printer/queue and registry state afterward.
- **Verification boundaries:** Automated IME geometry checks do not establish real Microsoft Pinyin interaction, and Linux IME remains deferred. Hosted-runner resource measurements are observations, not performance acceptance thresholds.
- **Windows/WSL host shell:** In WSL, use `/mnt/...` paths while keeping a Windows working directory for host tools, quote environment overrides (inherited `PATH` may contain spaces/parentheses), and ensure the intended Weston binary is on `PATH` for Wayland tests.
