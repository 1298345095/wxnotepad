# wxnotepad

**wxnotepad** is a lightweight, native cross-platform text and code editor that brings [Notepad4](https://github.com/zufuliu/notepad4)'s editing experience to Windows and Linux.

Instead of wrapping `wxStyledTextCtrl`, wxnotepad compiles Notepad4's custom Scintilla core directly behind a [wxWidgets](https://www.wxwidgets.org/) platform adapter. One core owns the document buffer, undo history, save point, search engine, and syntax lexers, preserving Notepad4's editing behavior and performance while using native menus, dialogs, and platform integration.

## Highlights

- **Notepad4 Editing Core** — Single-buffer text engine with multi-selection, rectangular selection, line/block editing, code folding, bookmarks, visual brace matching, auto-indent, word completion, paired-delimiter insertion, hex color calltip preview/editing, and Per-Monitor V2 DPI scaling (with GDI/Direct2D rendering on Windows).
- **Search & Replace** — Modeless Find and Replace with Notepad4's Boost and POSIX regex engines, backslash escape transforms, Find All, Select All, Replace in Selection, occurrence marking, and independent search/replace histories.
- **Syntax Highlighting** — 89 base syntax schemes (113 catalog entries including dialects) covering C/C++, Python, JavaScript/TypeScript, Rust, Go, Lua, HTML/XML, CSS/SCSS/Less, JSON, Shell, Markdown, and more. Supports automatic detection by extension, shebang, and header, plus customizable styles and System/Light/Dark color modes.
- **Encodings & Line Endings** — Full Notepad4-compatible codec catalog (UTF-8 with/without BOM, UTF-16, GBK, GB18030, Big5, Shift-JIS, EUC, ISO-2022, ISO/Windows/DOS/Mac/EBCDIC single-byte encodings) with explicit reload/save conversion and CRLF/LF/CR normalization.
- **Built-in Text & Web Tools** — Case, tab/space, radix, Base64, URL, and HTML/XML conversions; line sorting, alignment, wrapping, and deduplication; CSS/JS/JSON compress and pretty-print; expression evaluation; Simplified/Traditional Chinese, width, and Japanese kana transliteration; printing, favorites, recent files, file-change monitoring, and auto-save.
- **Settings, Portable Mode & Localization** — Notepad4-compatible INI settings supporting both portable mode (storing configuration next to the binary) and user-config directories, extensive command-line options, and UI localization in English, 中文(简体), and 中文(繁體).

## Platform Support

| Platform | Status | Notes |
| --- | --- | --- |
| **Windows 10 / 11 (x64)** | Supported | MSVC, GDI & Direct2D rendering, Per-Monitor V2 DPI, Windows IME validated (Microsoft Pinyin). |
| **Linux (x64, Ubuntu 26.04+)** | Supported | GCC 15, GTK3 on both Wayland and X11. Linux IME validation is currently deferred. |
| **macOS** | Planned | Future work. |

wxnotepad focuses on the editor itself and does not port Notepad4's standalone file browser (`matepath`); folder actions open the system file manager.

## Building from Source

### Prerequisites

- **Common:** Git, Python 3.14+, CMake 3.25+, an x64 C++23 compiler, and [vcpkg](https://github.com/microsoft/vcpkg)
- **Windows:** Visual Studio / MSVC (x64), PowerShell 7
- **Linux:** Ubuntu 26.04+ x64, GCC 15, Ninja, GTK3/Wayland dev packages (`gtk+-3.0`, `wayland-egl`, `wayland-cursor`), and a desktop environment (keep WSL checkouts and builds on the Linux filesystem)

`vcpkg.json` pins the registry baseline and wxWidgets **3.4.0#1**, and `vcpkg-configuration.json` wires in the local overlay ports under `vcpkg/ports` (trimmed wxWidgets without `wxSTC`, GTK3, GNU gettext host tools, and QuickJS-ng on Linux).

### 1. Provision dependencies with vcpkg

Run from the repository root using a matching `--host-triplet`:

```powershell
# Windows
vcpkg install --triplet x64-windows-static-md --host-triplet x64-windows-static-md --x-install-root=<vcpkg-root>/installed
```

```sh
# Linux
vcpkg install --triplet x64-linux --host-triplet x64-linux --x-install-root="$HOME/vcpkg/installed"
```

`tools/build.py` reuses an existing vcpkg installation (it does not install packages). Pass `--vcpkg-root <path>` or set `VCPKG_ROOT` if vcpkg is not at `~/vcpkg`. See [`docs/building.md`](docs/building.md) for linking details, SDK verification, and development-output runtime paths.

### 2. Configure, build, and run

**Windows (PowerShell 7):**

```powershell
python -X utf8 tools/build.py --vcpkg-root <vcpkg-root>
./build/cmake/Release/wxnotepad.exe
```

**Linux (native filesystem / WSL):**

```sh
python3 tools/build.py --vcpkg-root "$HOME/vcpkg"

# Required by GLib after vcpkg cleans its staging tree
export GIO_LAUNCH_DESKTOP="$HOME/vcpkg/installed/x64-linux/libexec/gio-launch-desktop"

GDK_BACKEND=wayland ./build/cmake/wxnotepad
# or
GDK_BACKEND=x11 ./build/cmake/wxnotepad
```

**Upstream Notepad4 core options:**

- By default, `tools/build.py` fetches the pinned Notepad4 commit into `build/` and applies [`patches/original-core.patch`](patches/original-core.patch).
- Pass `--source <path-to-notepad4>` to reuse a local Notepad4 checkout (it is never modified).
- For offline builds (e.g., copying into WSL), run `--prepare-only` once to produce `build/notepad4-source.tar`, then pass `--archive <path>`. Archives are verified against `patches/source.sha256`.

## Testing & Code Quality

Most tests launch real GUI windows and require an active desktop session.

- **Quick test via build script:** append `--test` to `tools/build.py`.
- **Windows regression runner** (run serially on the normal, unlocked desktop; use a fresh `--report-dir` per run):
  ```powershell
  python -X utf8 .github/scripts/ci.py test --backend windows --cmake-dir build/cmake --report-dir .ci/reports/local-windows-01
  ```
- **Linux CTest (Wayland & X11):**
  ```sh
  GDK_BACKEND=wayland ctest --test-dir build/cmake --output-on-failure
  GDK_BACKEND=x11 ctest --test-dir build/cmake --output-on-failure
  ```
- **Formatting, linting & structural rules:** C++ sources under `src/` and `tests/` use **clang-format 23.1.2** (`.clang-format`); Python scripts under `.github/scripts/`, `tools/`, and `tests/` use **Ruff 0.17.6** (`ruff.toml`). Install both from `.github/requirements-quality.txt` into a local venv, then run:
  ```sh
  ruff check .github/scripts tools tests
  ruff format --check .github/scripts tools tests
  python -X utf8 .github/scripts/checks.py rules
  ```
- **CLI helpers:** pass `--help` to `.github/scripts/ci.py`, `.github/scripts/checks.py`, `.github/scripts/check_sdk.py`, or `.github/scripts/binary_size.py` for full options. See [`docs/building.md`](docs/building.md) for test-runner notes and coverage setup.

## Project Layout

- `src/` — Layered C++23 modules (`app`, `editor`, `document`, `search`, `syntax`, `settings`, `text`, `diagnostics`), built as `editor_runtime`, `editor_features`, and `app_shell` (`cmake/Targets.cmake`). Layer boundaries are enforced by `checks.py rules`.
- `po/` — Gettext localization catalogs (`languages.json`, `wxnotepad.pot`, `zh_CN.po`, `zh_TW.po`, and `wxstd/`).
- `patches/` — Pinned upstream Notepad4 core patch and SHA-256 verification metadata.
- `tools/` — Build, localization, scheme-import, and GUI test-runtime tooling (see [`tools/README.md`](tools/README.md)).
- `tests/` — Native GUI, encoding, search, syntax, and headless fuzz tests.

## Documentation

| Document | Topic |
| --- | --- |
| [`docs/building.md`](docs/building.md) | SDK setup, linking model, test runners, and quality checks |
| [`docs/menu-map.md`](docs/menu-map.md) | Delivered menus, submenus, and shortcuts |
| [`docs/command-line.md`](docs/command-line.md) | Command-line options, startup search, and window routing |
| [`docs/encoding.md`](docs/encoding.md) | Encoding detection, conversion rules, and codec catalog |
| [`docs/settings.md`](docs/settings.md) | Settings lifecycle, portable mode, and Notepad4 INI compatibility |
| [`docs/localization.md`](docs/localization.md) | UI languages and gettext translation workflow |
| [`docs/chinese-conversion.md`](docs/chinese-conversion.md) | Simplified/Traditional Chinese document conversion |
| [`docs/file-times.md`](docs/file-times.md) | File timestamp preservation and updates |
| [`docs/windows-font-quality.md`](docs/windows-font-quality.md) | Windows DPI scaling and font rendering |
| [`docs/diagnostics.md`](docs/diagnostics.md) | Opt-in native input, clipboard, and shutdown tracing |
| [`docs/fuzzing.md`](docs/fuzzing.md) | Headless Clang/libFuzzer testing |
| [`docs/observations/`](docs/observations/) | Platform, IME, syntax, search, and feature validation records |
| [`patches/README.md`](patches/README.md) | Pinned Notepad4 core revision and patch maintenance |
| [`tools/README.md`](tools/README.md) | Repository tools and scheme importers |
| [`GLOSSARY.md`](GLOSSARY.md) & [`docs/adr/`](docs/adr/) | Project terminology and architecture decision records |

## License & Third-Party Notices

wxnotepad is licensed under the GNU General Public License v3.0 — see [`LICENSE`](LICENSE).

See [`licenses/README.md`](licenses/README.md) for third-party notices covering Notepad4 (BSD 3-Clause & Boost Software License 1.0), Scintilla, wxWidgets (wxWindows Library Licence), Unicode Data, and QuickJS-ng (Linux).
