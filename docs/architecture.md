# Code structure and evolution constraints

Design invariants and open constraints for the original-core + wxWidgets architecture. Module layout and target dependencies live in `src/` and `cmake/Targets.cmake`; layering and `Scintilla::Internal` boundaries are enforced by `python -X utf8 .github/scripts/checks.py rules`.

## Core invariants

- **Single text model:** The pinned original core owns live UTF-8 text, undo/redo history, save point, selections, styling, and fold state. Do not introduce a duplicate wx text/undo model or a second search engine.
- **Document byte offsets:** Core positions and search offsets are UTF-8 byte offsets, never GUI string indices.
- **Narrow `Send()` usage:** Concentrate `EditorControl::Send()` protocols (message ordering, temporary buffers, capture validity, undo grouping) inside feature modules rather than wrapping every message individually.
- **Threading:** Document mutations, editor commands, and wx GUI operations stay on the GUI thread. Parallel layout workers only use native-only measurement behind `src/editor/platform/text_measurement.h` with immutable GUI-thread font snapshots and separate GDI or Pango/Cairo state; never select fonts into a drawing `wxDC` or mutate `wxFont` off the GUI thread. Join layout workers before replacing graphics or fonts.
- **Ownership and lifetime:** One document per `EditorFrame`. Sessions borrow `EditorControl`; disconnect session callbacks and stop observer timers before frame destruction. UI widgets are presentation state, never authoritative for text or dirty state.
- **Concrete modules:** Keep wx types where useful and keep syntax catalog tables static. Do not add a service container, generic event bus, universal command framework, or dynamic lexer plugin loader unless a concrete caller requires one.

## Performance and unimplemented boundaries

- **Style-buffer memory:** Styling allocates memory proportional to document bytes (~106 MiB RSS observed on a 100 MiB C++ file; see `docs/observations/syntax-README.md`). Switching an already-styled document to Plain Text does not release its allocated style buffer. Keep temporary I/O buffers short-lived and measure before choosing a large-file styling threshold or storage change.
- **Incomplete platform stubs:** `WxSurface::Layout` returns null and original-core popup-menu methods are stubs; complete the interface before exposing capabilities that depend on them.
- **Deferred capabilities:** Non-stream drag/drop payloads (rectangular/line selection tags, files, shell objects, app-specific formats) and Linux IME remain deferred.
- **Allocation-failure tests:** Keep general allocation sweeps inside in-process modules (such as `CompletionCandidates`); target native popup failures before toolkit construction so sweeps do not enter unrelated `noexcept` toolkit callbacks.

## Open architectural decisions

- [ADR 0001](adr/0001-wxwidgets-as-preferred-ui-toolkit.md) remains `proposed`. Implemented code uses this route, but do not silently change its status until full text layout, accessibility, Linux IME, and remaining gaps are explicitly decided.
- [ADR 0002](adr/0002-preserve-editing-behavior-with-incremental-migration.md) and [ADR 0003](adr/0003-import-settings-and-support-portable-mode.md) remain accepted for Windows/Linux scope, selective upstream reuse, and portable/system settings.
