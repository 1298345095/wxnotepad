# Large File Mode original observations

Fixed reference: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
`original.json` independently captures the actual File Mode / Large File Mode
and Reload / Large File Mode commands on Windows. The original public editor
interfaces supply bytes, storage options, view, markers, history and savepoint
state. The executable SHA256 is included. Inputs are literal bytes; wxnotepad
was not used to obtain the expected values.

Conversion retains styles (`256` for these C++ samples), clears read-only
editing, selection, markers and undo/redo, and establishes a savepoint. Reload
uses style-free large storage (`257`), retains the same-path selection and
read-only mode, and reads the file again. Subsequent New retains large storage
and removes styles.

The `close-*` observations expose an original defect: conversion marks edited
text clean, so New discards it without a Save prompt. For #313 the user approved
preserving pre-conversion text dirtiness while keeping original storage/history
resets. New tests cover this correction; the original capture is unchanged.

Receipts and harness are outside the repository under
`F:/wxnotepad-evidence/file-mode-window-behavior-2026-12-01/313/`:
`original-probe-05/summary.json`, `original-05/original.json`,
`capture_original.py` and `policy-proposal.md`.

`encoding.json` captures reloading disk bytes `ABCD` with a distinct UTF-16LE
current encoding; `encoding-view.json` additionally captures reversed byte
selection. `cancel.json` and `missing.json` capture the original conversion
fallback when reload is cancelled or cannot read the current path. `view.json`
captures nonzero horizontal/vertical view and document indentation preferences.
The external `original-measurement-01/measurement.json` independently verifies
the 10/100 MiB terminal search/edit and exact Save bytes with large style-free
storage. Timing and memory observations describe their respective hidden native
hosts and are not performance thresholds.
