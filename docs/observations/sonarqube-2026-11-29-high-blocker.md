# Main High / Blocker remediation

Baseline: `0c263c6ef8e4edd147084584518d8d49b512304e`, project
`1298345095_wxnotepad`, branch `main`.

The SonarCloud MQR severity queries returned 353 High and 11 Blocker open or
confirmed issues. The [issue ledger](sonarqube-2026-11-29-high-blocker-review.json)
records every issue key, baseline location and treatment.

## Code changes

273 baseline High/Blocker findings are addressed in code:

- Keep menus, menu items, unattached sizers and synchronous test windows in
  `unique_ptr` until their receiving owner takes over. Menu builders return an
  owning pointer. Preserve parent-owned controls and deferred native destruction.
- Publish clipboard test data according to the actual wx port contract: GTK owns
  the object on entry, while MSW takes ownership only when `OleSetClipboard`
  succeeds. The shared helper frees data after an MSW failure.
- Make resource guards non-copyable, name lambda captures and optional presence
  checks, remove hidden logical-operand side effects, and use unambiguous C++
  identifiers and escaped tabs.
- Split parsing, initialization, formatting, language detection, settings and
  regression scenarios into named operations. Preserve the original command
  ordering, assertions, timeouts, fixture bytes and editing results.
- Use literal numeric format strings and a bounded first-NUL search in Modify
  Number. This also removes the two Medium S5813 security findings in that code.
- Split the Python capture, native keyboard, clipboard, packaging and lexer
  extraction operations while preserving their CLI and observation protocols.

## Verified dispositions

The main-branch dispositions were applied with individual source explanations and
then verified by an exact-key `FALSE_POSITIVE` query:

| Rule | Count | Evidence |
| --- | ---: | --- |
| S5025 | 84 | wx constructor/protocol ownership and the matching destruction path |
| S5008 | 3 | Required wx IPC / Scintilla DocWatcher opaque-pointer override signatures |
| S959 | 4 | Local cleanup of X11 macros colliding with C++ identifiers |
| S5145 | 7 | Fixed hexadecimal byte formatting or private, independently observed regression fixture diagnostics |

The first three rows are 91 of the requested High findings. The last row contains
seven Low security findings that contributed to the main quality-gate failure.
The ownership review uses wxWidgets `v3.3.4`, commit
`6a42a4b999b127cf28a8b5fe686da6b8ca93a9b8`; Scintilla interfaces use the pinned
Notepad4 commit `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`. Each ledger entry gives
the source SHA-256, locations and submitted rationale. The other 66 S5025 findings
received code changes after inspection exposed ownership gaps.

Rules, quality-gate thresholds, source scope and coverage scope remain enabled.
Main still reports the 273 code findings until the proposed code is analyzed in
that branch; the PR check reports the analysis for the proposed revision.

## Validation

- Canonical clang-format 23.1.2 check: 620 tracked source files passed before
  adding the shared clipboard header; the header also passed the same formatter.
- Ruff 0.17.6 formatting and lint, and Python 3.14 bytecode compilation passed
  across the 273 Python files.
- Existing capture protocol tests: 21 passed, including physical modifier
  rejection, focus ownership, Num Lock restoration, failure cleanup, CLI paths,
  embedded NULs and captured history.
- Formatter differential: 41,340 cases match the baseline for resulting document
  bytes, anchor/caret, replacement count and Scintilla message ordering. Inputs
  cover frozen fixtures, JS/CSS/JSON, EOLs, indentation, partial selection,
  disabled schemes, long buffers and deterministic random combinations. Styles
  are synthesized using the pinned lexer constants; native lexing remains part
  of the original GUI regressions.
- Numeric formatting: 200,012 cases match; INI classification: 400,096 cases
  match. Both differential checks passed ASan and UBSan through the standard
  `ci.py probe` runner. LeakSanitizer was disabled for the successful retry
  because this sandbox uses ptrace.
- Existing Python helper discovery in the local container: 210 passed, 27
  platform/tool-dependent skips, and one Xvfb-dependent case awaits an X11 test
  environment. Native Windows, X11, Wayland, clang-tidy, coverage and SonarCloud
  validation run through the existing PR workflows.
