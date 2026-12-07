# Reload with file variables

File → Reload → With File Variables (Alt+F8) enables file variables and encoding
declarations for that load. It leaves `NoFileVariables` and `NoEncodingTags` in
the user's settings unchanged. Ordinary Open, Revert/F5 and With Encoding/F8
retain their own configured behavior.

## Approved differences from the original

Issue #366 approved two explicit corrections on 2026-12-07:

- The original menu says **No File Variables**, but its actual handler clears
  both disable flags while loading. Keep that observed function and name it
  **With File Variables / 应用文件变量 / 套用檔案變數**.
- When Save is accepted but character-loss confirmation is cancelled, stop the
  reload immediately. Do not reproduce the original extra Save As dialog. Keep
  the existing ordinary Save cancellation and codec rules.

The original's extra Save As followed by Cancel preserved the complete observed
document state and disk bytes. This does not establish unapproved data loss.
Its accepted supplementary-character sample saved two `?` bytes on Windows;
the migrated command uses the already approved platform save behavior.

## Independent reference

The pinned original is Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`; the executable SHA-256 is
`1425c9a4b5ab2ea1fa3ba088f38dd987b763b7b8feff23dde6243f7855e86a78`.
The [reviewed observations](../../tests/fixtures/reload_file_variables/original.json)
retain 18 completed scenarios and a separate native Alt+F8 capture, including
source JSON hashes, public state, independent Save Copy hashes and responses.
Failed capture attempts remain separate in the external evidence.

With explicit default CP1252, an initial `C0 FF` body and a CP1251 declaration,
the original four combinations behaved as follows. Widths are tab/indent;
configuration columns are NoFileVariables / NoEncodingTags.

| Disable flags | Initial load | Alt+F8: disk `C1 FE`, widths 9/5 | Later ordinary Open: `C2 FD`, widths 11/6 |
| --- | --- | --- | --- |
| 00 | CP1251, Ая, spaces 7/3 | CP1251, Бю, spaces 9/5 | CP1251, Вэ, spaces 11/6 |
| 01 | CP1252, Àÿ, spaces 7/3 | CP1251, Бю, spaces 9/5 | CP1252, Âý, spaces 11/6 |
| 10 | CP1251, Ая, tabs 4/4 | CP1251, Бю, spaces 9/5 | CP1251, Вэ, tabs 4/4 |
| 11 | CP1252, Àÿ, tabs 4/4 | CP1251, Бю, spaces 9/5 | CP1252, Âý, tabs 4/4 |

Save Copy used the current loaded encoding and matched independent disk bytes.
The original .txt samples kept Text File; they do not establish behavior for
every manually selected scheme or current/source encoding pair.

## Load and save lifecycle

Untitled documents disable the menu and ignore Alt+F8. Clean named documents
read without a save question. Dirty named documents offer Save, Discard or
Cancel before reading. Save must complete before the new read; Discard leaves
disk alone; Cancel leaves the live document alone. A completed Save keeps its
normal effects even if the following read fails.

A successful same-path load preserves the current scheme, protection, selection
and viewport, reapplies file-variable indentation and word wrap, establishes
the new savepoint and clears Undo/Redo. Cancellation and failed reads preserve
the state at the start of that read. The load intent supplies a local copy of
encoding options, so modal cancellation and read failure cannot leak temporary
preference changes.

The native acceptance fixture is `reload_file_variables`; its cases are appended
after existing CTest registrations. It exercises native menu and accelerator
routes, public state, actual Undo/Redo and independently read file bytes on
Windows and private X11/Wayland sessions.
