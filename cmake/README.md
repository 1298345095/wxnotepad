# CMake layout

The top-level `CMakeLists.txt` declares the project and build options, handles the
fuzz-only entry point, and includes the build modules in dependency order.

| Module | Responsibility |
| --- | --- |
| `Dependencies.cmake` | Find the exact wxWidgets deps and validate the prepared Notepad4 source revision. |
| `Targets.cmake` | Define `notepad4_core`, `editor_runtime`, `editor_features` and `app_shell`, including their sources, dependencies, diagnostics and generated icon. |
| `Platform.cmake` | Configure Windows/GTK sources and libraries, compiler compatibility flags and the shared `add_gui_program` helper. |
| `Localization.cmake` | Generate language data, build catalogs and define installation rules. |
| `Tests.cmake` | Define `add_editor_test` and include the ordered test groups below. |
| `Coverage.cmake` | Instrument the project targets after application and test targets have been defined. |
| `SizeOptimizations.cmake` | Apply Release data/code elimination and supported Linux RELR links; expose optional IPO. |

These files use `include()` in the top-level directory scope. Relative source
paths, generated files, executable locations and CTest working directories
therefore retain their existing base directories. Coverage also continues to
enumerate the same directory's targets. The existing `tests/fuzz` subdirectory
keeps its own targets and output directory in ordinary and fuzz-only builds.

## Test registration

`Tests.cmake` includes these contiguous groups in their original registration
order:

| Group | Tests |
| --- | --- |
| `tests/Process.cmake` | Deps probes, fuzz corpus replay (`tests/fuzz`), process runners, settings lifecycle, diagnostics and localization. |
| `tests/Application.cmake` | Application commands, document tools, window/menu behavior and file operations. |
| `tests/Editor.cmake` | Clipboard, encoding, input, text transformations, measurement and rendering. |
| `tests/SyntaxAndSearch.cmake` | Syntax, folding, completion, file workflows and search. |
| `tests/NativeRegressions.cmake` | Ordered includes for the native regression groups in `tests/native/`, from rendering and editing through codecs, search dialogs, platform integration, RTL and boundary checks. |

The CI runner assigns tests to runner partitions using the CTest listing order.
Private-display sessions use the same order without timing history, or balance
recorded durations while retaining registration order inside each session.
Keep the include and registration order stable when moving existing tests.
When splitting a group, keep target setup and test properties together and
include the pieces in place. Later groups may reuse targets from earlier ones.
Append new tests at the end of the final group in `tests/NativeRegressions.cmake`
(or a new `.cmake` file included at its end) rather than creating per-feature
`add_subdirectory()` stubs under `tests/`. Only `tests/fuzz` stays a subdirectory
because it also serves as the standalone `WXNOTEPAD_FUZZ_ONLY` entry point.
