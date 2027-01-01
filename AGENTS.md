## Agent rules

- **Worktrees:** Authorized to run `codegraph init` in each new worktree. Reuse an existing `.codegraph/` index; if initialization fails, report it and follow the global CodeGraph fallback.
- **Code reuse:** Prefer adapting suitable code from Notepad4 and wxSTC sources when it fits project requirements and maintainability.
- **Local upstream sources:** Look for sibling checkouts next to the main repo: `../wxWidgets` (compare against the pinned release tag) and `../notepad4`.
- **Local SDK & builds:** On Windows, reuse existing `build/native` (its `CMakeCache.txt` records the local SDK path); in WSL, reuse `~/vcpkg`, `~/wxnotepad-sdk/`, and `~/wxnotepad-build/` before creating new SDK or build directories.
- **Issues & triage:** Issues and specs live in GitHub Issues (prefer a GitHub integration/plugin, fallback `gh` CLI). PRs are not a triage/request surface; wayfinding maps use a parent issue with child issues. Use default canonical triage labels (`needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`).
- **Domain docs:** Single-context layout (`GLOSSARY.md` and `docs/adr/`). Use glossary vocabulary and flag ADR conflicts explicitly rather than silently overriding them.
- **Native validation:** Use `.github/scripts/ci.py`, `checks.py`, and `check_sdk.py` (`--help` for flags). Default local validation to affected tests and necessary native interaction checks; use CI for full regression. Run the full suite locally only for a specific need, and explain the reason first.
