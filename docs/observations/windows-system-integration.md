# Windows System Integration

Ticket #333 compares with pinned Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`, `Dialogs.cpp`'s
`SystemIntegrationDlgProc`, registration helpers, and the `/z` startup branch.
The entry is under Settings → Advanced Settings, immediately before Open
wxnotepad.ini. Linux retains its existing external-document tools and has no
Windows registration dialog.

The dialog reads the effective Windows registrations when opened and after
Apply. An editor without an elevated token displays read-only settings and
explains Tools → Run as Administrator. It does not introduce a separate elevation
prompt. Apply keeps the dialog open; OK closes after confirmed success; Cancel
leaves pending choices unapplied. Changes already applied remain applied after
Cancel. Failed writes stay visible together with the actual readback state.
Apply/readback feedback extends the original's OK/Cancel-only dialog as required
by the ticket.

wxnotepad uses its own Explorer verb `HKCR\*\shell\wxnotepad` and application
class `HKCR\Applications\wxnotepad.exe`. The Explorer caption and application
friendly name are editable. Both commands quote the complete executable and
`%1` pathname. The explicit process AppUserModelID defaults to
`wxnotepad Text Editor`; `[Flags] ShellAppUserModelID` selects another identity.
Enabling the Jump List enables and saves `[Flags] ShellUseSystemMRU`, then
successful ordinary opens/saves notify the Shell when that flag is enabled.
Registration metadata does not establish actual Shell opening or Jump List
presentation; native acceptance checks observe those separately.

Notepad replacement follows the original 64-bit machine IFEO registration for
`notepad.exe`: `Debugger` is `"<wxnotepad executable>" /z`, `UseFilter=0`, and the
top-level app execution alias redirects are removed. Restore removes the
replacement's default/debugger values and writes the original Windows 11 alias
redirect defaults, preserving Windows-created filter subkeys. An unchecked
replacement belonging to another executable is left untouched. A replacement
changed by another application while the dialog is open is not removed during
restore.

Moving a portable directory does not move Windows registrations. A new copy
shows an old executable command or mismatched application identity explicitly,
with the checkbox unchecked as in the original. Enabling that option registers
the new copy. Unchanged options do not rewrite or remove the old registrations.

`/z` consumes the debugged Notepad executable argument and treats the remaining
filename as one path even when MultiFileArg is enabled. In this compatibility
context, `/p <file>` prints to the default queue and `/pt <file> <printer>` prints
to the exact named queue. `/pt` also accepts two trailing opaque metadata operands,
including empty strings; it accepts exactly two or four operands. Printing reads
an existing readable file in an independent window. Ordinary `/p` placement and
ordinary opening/reuse retain their existing behavior. See
[Native printing](native-printing.md) for the print contract and validation.

The registered Cancel checks use the real packaged application and three
existing UI languages. Mutation probes require explicit
`WXNOTEPAD_INTEGRATION_TEST_VM=1` authorization and an already elevated editor in
an isolated Windows VM. Preserve recursive registry keys, security and the
current default handler before running registration/replacement probes. The
Shell-open probe checks the actual child image, Unicode pathname and exact
saved document bytes, rather than accepting a stored command as proof of opening.

After preserving the isolated VM's initial state, the guarded manual probes can
replay the actual registration and file-open flow. Set
`WXNOTEPAD_INTEGRATION_TEST_VM=1` in that VM process and use a fresh evidence
directory for every invocation. Stage the executable and locale catalogs in an
owned portable directory with an adjacent owned `wxnotepad.ini`, using the default
AppID for these probes. Shell-launched children do not carry the dialog probe's
private `--config` argument; the adjacent INI keeps their configuration owned and
consistent:

```text
python tests/system_integration_process.py <owned-wxnotepad.exe> <fresh-evidence> register
python tests/system_integration_shell_open.py <owned-wxnotepad.exe> <fresh-evidence> context
python tests/system_integration_process.py <owned-wxnotepad.exe> <fresh-evidence> replace
python tests/system_integration_shell_open.py <owned-wxnotepad.exe> <fresh-evidence> notepad
python tests/system_integration_process.py <owned-wxnotepad.exe> <fresh-evidence> restore
python tests/system_integration_process.py <owned-wxnotepad.exe> <fresh-evidence> remove
```

The registry-changing dialog steps require an already elevated editor. The
Shell-open probe accepts a normal child and verifies its actual image and saved
document bytes. Taskbar Jump List acceptance additionally uses the actual native
recent-document item; the direct application-class Shell API experiment is a
diagnostic record outside the deliverable, with its failures retained.
