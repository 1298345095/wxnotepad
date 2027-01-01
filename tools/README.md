# Repository Tools

Maintained build, localization, syntax-import, and GUI test-runtime tools for `wxnotepad`.
Windows-only original Notepad4 / Win32 NLS capture utilities and portable encoding-table
generators live in [tests/reference_capture/README.md](../tests/reference_capture/README.md).

## Top-level entry points

| File | Purpose |
| --- | --- |
| `build.py` | Prepare the pinned upstream Notepad4 core, configure/build `wxnotepad`, and optionally run CTest. |
| `localization.py` | Extract, update, validate, and compile gettext `.po`/`.mo` catalogs and language metadata. |
| `prepare_directwrite.py` | Adapt the pinned Notepad4 DirectWrite backend during Windows CMake configuration (`cmake/Platform.cmake`). |
| `prepare_toolbar_art.py` | Regenerate embedded multi-DPI toolbar PNG strips (`src/app/toolbar_art.h`) from the pinned Notepad4 checkout. |

## Subpackages

### `common/`
Small shared helpers imported as `tools.common.*` across CI scripts, tests, and capture tools:
- `cmake_cache.py` — Read typed entries from a configured `CMakeCache.txt`.
- `report_paths.py` — Constrain CLI-selected report paths to stay within the working directory.

### `runtime/`
Isolated GUI execution, app-state observation, and release resource benchmarking (`tools.runtime.*`):
- `xvfb_session.py` — Run commands on an authenticated private `Xvfb` display.
- `clipboard_isolated.py` — Run native X11/Wayland clipboard and focus checks inside private Xvfb/Weston + D-Bus sessions.
- `weston_scene.py` — Match owned, mapped toplevel surfaces in Weston scene-graph snapshots.
- `app_observation.py` — Read published app state snapshots and send observation commands.
- `resources.py` — Benchmark Release startup, idle memory, and native edit flows across independent processes.

### `schemes/`
Offline importers reproducing syntax, style, completion, and filename-association data from the pinned Notepad4 revision (`tools.schemes.*`):
- `scheme_data.py` — Shared pinned-Git reader, provenance header builder, and lexer/style serializer.
- `update_schemes.py` — Unified CLI importer for all enabled syntax scheme headers (`src/syntax/generated/*_scheme_data.h`).
- `update_markup_schemes.py` — Reproduce HTML/XML embedded JavaScript and CSS style tables (`src/syntax/generated/markup_scheme_data.h`).
- `style_profiles.py` — Import runtime style keys/defaults (`src/syntax/generated/style_profiles.h`) and the distributed dark profile.
- `update_completion_cache.py` — Import completion caches and keyword indentation tables (`src/editor/generated/*.h`).
- `update_detection_extensions.py` — Import filename-association precedence tables (`src/syntax/generated/detection_extensions.h`).
