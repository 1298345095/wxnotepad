# Building, testing, and quality checks

This guide covers deps provisioning, linking boundaries, upstream core preparation, native GUI test runners, and code-quality checks for `wxnotepad`.

## Prerequisites

- **Common:** Git, Python 3.14+, CMake 3.25+, an x64 C++23 compiler, and [vcpkg](https://github.com/microsoft/vcpkg) with wxWidgets **3.4.0#1**
- **Windows:** Windows 10/11 x64, Visual Studio / MSVC (x64), PowerShell 7
- **Linux:** Ubuntu 26.04+ x64, GCC 15, Ninja, GTK3 and Wayland development packages (`gtk+-3.0`, `wayland-egl`, `wayland-cursor`), and a working desktop environment. When using WSL, keep both the checkout and build tree on the Linux filesystem.

## vcpkg deps and linking model

[`vcpkg.json`](../vcpkg.json) pins the registry baseline and wxWidgets port revision (**3.4.0#1**), and [`vcpkg-configuration.json`](../vcpkg-configuration.json) selects [`vcpkg/ports`](../vcpkg/ports) as the overlay-ports directory. The overlays provide GNU gettext 0.23.2 (host tools only), QuickJS-ng on Linux, and the project's trimmed wxWidgets/GTK recipes (with `wxSTC` disabled).

Provision dependencies from the repository root with a matching `--host-triplet` so host-only gettext tools match the native platform. Use the same command when updating an existing deps installation:

```powershell
# Windows
vcpkg install --triplet x64-windows-static-md --host-triplet x64-windows-static-md --x-install-root=<vcpkg-root>/installed
```

```sh
# Linux
vcpkg install --triplet x64-linux --host-triplet x64-linux --x-install-root="$HOME/vcpkg/installed"
```

Adapt the installation path to `<vcpkg-root>/installed` on your machine. `tools/build.py` reuses an existing vcpkg installation and never runs `vcpkg install`; pass `--vcpkg-root` or set `VCPKG_ROOT` when vcpkg is not at `~/vcpkg`. CMake requires wxWidgets **3.4.0** exactly.

### Static vs. dynamic linking

- **Windows (`x64-windows-static-md`):** Third-party libraries are linked statically against the dynamic Microsoft C/C++ runtime (`/MD` for Release, `/MDd` for Debug). `tools/build.py` selects this triplet automatically.
- **Linux (`x64-linux`):** wxWidgets, GTK, QuickJS-ng, and other application dependencies are linked statically, while `glibc`, `libstdc++`, `libgcc`, and native X11/Wayland/D-Bus system interfaces remain dynamic. The D-Bus port requires a shared library, which is bundled with Linux development build outputs; other native interfaces resolve from the system. Static linking does not remove the system runtime requirement.

### Deps capability verification

`tests/deps_capabilities.cpp` (CTest `deps_retained_capabilities`) verifies retained wxWidgets capabilities, trimmed-deps compile flags, and C++23 `std::print`/`std::println` formatted UTF-8 output. `.github/scripts/check_deps.py` checks the configured vcpkg installation and packaged runtime dependency footprint (confirming `wxSTC` is absent and no unexpected shared libraries are bundled). Linux GCC coverage uses the matching `gcov-15` executable.

## Preparing the upstream Notepad4 core

`tools/build.py` stages the pinned Notepad4 Scintilla core (`scintilla/` and `License.txt`) into `build/original-core` and applies [`patches/original-core.patch`](../patches/original-core.patch):

- **Default (online):** Fetches the exact pinned commit into `build/upstream` automatically.
- **Local checkout (`--source <path-to-notepad4>`):** Archives the pinned commit from an existing local Notepad4 checkout without checking out or modifying any files in it.
- **Offline / WSL archive (`--prepare-only` / `--archive <path>`):** Run `--prepare-only` once to generate `build/notepad4-source.tar`, copy it into the offline or WSL environment, and pass `--archive /path/to/notepad4-source.tar`. Archive SHA-256 is verified against [`patches/source.sha256`](../patches/source.sha256) before extraction.

See [`patches/README.md`](../patches/README.md) for patch provenance and upgrade instructions, and [`licenses/README.md`](../licenses/README.md) for dependency notices.

## Building and running

### Windows (PowerShell 7)

```powershell
python -X utf8 tools/build.py --source <path-to-notepad4> --vcpkg-root <vcpkg-root> --test
./build/cmake/Release/wxnotepad.exe
```

### Linux (native filesystem / WSL)

```sh
python3 tools/build.py --source /path/to/notepad4 --vcpkg-root "$HOME/vcpkg"
export GIO_LAUNCH_DESKTOP="$HOME/vcpkg/installed/x64-linux/libexec/gio-launch-desktop"
GDK_BACKEND=wayland ./build/cmake/wxnotepad
GDK_BACKEND=x11 ./build/cmake/wxnotepad
```

**About `GIO_LAUNCH_DESKTOP`:** GLib desktop launches require this helper executable after vcpkg removes its package staging tree. Adjust the path if your deps root or triplet differs. The canonical `.github/scripts/ci.py test` runner resolves it automatically from the build's `CMakeCache.txt`. Development build outputs bundle their own copy of `libexec/gio-launch-desktop` and document the required `GIO_LAUNCH_DESKTOP` and library-path launch command in their `README.txt`; invoking the bare ELF directly does not configure these runtime paths.

For opt-in native input, clipboard, and shutdown tracing, see [`docs/diagnostics.md`](diagnostics.md) (disabled in ordinary builds).

## Running tests

`tools/build.py --test` and CTest run real GUI processes covering input, Undo/Redo, cross-process clipboard exchange, repaint/focus handling, native Open/Save/Save As/Close dialogs, byte-exact encoding roundtrips, newline insertion, search/replace dialogs and regex engines, and cancellation/write-failure state retention. Windows tests also check IMM composition/candidate placement and font consistency across scrolling and refocus.

These tests require a desktop session and fail on a GUI process error or timeout.

### Windows regression runner

Run Windows regressions serially on the normal, unlocked `Default` input desktop, using a fresh report directory for each attempt:

```powershell
python -X utf8 .github/scripts/ci.py test --backend windows --cmake-dir build/cmake --report-dir .ci/reports/local-windows-01
```

Notes:
- The runner records thread and input desktop names and rejects alternate desktops.
- Tests share the system clipboard and may focus their own windows while running.
- CTest preserves per-test timeouts and writes JUnit output on completion; there is no extra 10-minute batch cutoff.

### Linux (Wayland and X11)

```sh
export GIO_LAUNCH_DESKTOP="$HOME/vcpkg/installed/x64-linux/libexec/gio-launch-desktop"
GDK_BACKEND=wayland ctest --test-dir build/cmake --output-on-failure
GDK_BACKEND=x11 ctest --test-dir build/cmake --output-on-failure
```

CI and `.github/scripts/ci.py test` run Linux suites inside isolated private Xvfb and Weston + D-Bus sessions (see [`tools/README.md`](../tools/README.md)).

### Headless fuzzing and validation records

- Headless Clang/libFuzzer builds and corpus replay: [`docs/fuzzing.md`](fuzzing.md)
- Microsoft Pinyin human IME checks: [`docs/observations/windows-ime-validation.md`](observations/windows-ime-validation.md)
- Encoding roundtrips and compatibility deltas: [`docs/encoding.md`](encoding.md)
- Search validation record: [`docs/observations/search-README.md`](observations/search-README.md)

## Code quality and CI scripts

GitHub Actions (`.github/workflows/`) build and test Windows and isolated Linux X11/Wayland, run formatting/lint/structural rules and static analysis, run CodeQL, and run headless fuzzing.

Pass `--help` to any local helper for full flags:
- `.github/scripts/ci.py`
- `.github/scripts/checks.py`
- `.github/scripts/check_deps.py`
- `.github/scripts/binary_size.py`

### Formatting, linting, and structural rules

Install the pinned quality tools from [`.github/requirements-quality.txt`](../.github/requirements-quality.txt) into a local virtual environment (for example `python -m venv .ci/quality-venv`):

- **C++ (`src/`, `tests/`):** `clang-format` **23.1.2** with [`.clang-format`](../.clang-format)
- **Python (`.github/scripts/`, `tools/`, `tests/`):** `ruff` **0.17.6** with [`ruff.toml`](../ruff.toml)

Run the same checks enforced by quality CI:

```sh
ruff check --fix .github/scripts tools tests
ruff format .github/scripts tools tests
python -X utf8 .github/scripts/checks.py rules
```
