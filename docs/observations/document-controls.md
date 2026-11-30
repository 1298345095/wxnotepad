# Clear Document and long-line boundary shortcuts

Reference: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`,
`src/Notepad4.cpp::IDM_EDIT_CLEARDOCUMENT`, `CMD_INCLINELIMIT` and
`CMD_DECLINELIMIT`, with `src/Notepad4.rc` menu order and accelerators.

Edit > Clear Document uses the original imported Scintilla `ClearAll` message.
It clears the whole document, resets selection to its start and participates in
text Undo/Redo. On a read-only document the original message keeps text and
history but still resets selection. The command remains enabled for a nonempty
read-only document; an empty document disables it. Clear Clipboard is a separate
command immediately after Clear Document.

Alt + keypad Add/Subtract works with either Num Lock state. The first press
when the long-line marker is hidden only enables its configured line/background
mode. Later presses adjust the existing global LongLinesLimit by one, clamped
to the original inclusive 0..4096 range, and update the current editor boundary.
The imported Scintilla SetEdgeColumn message repaints the marker immediately.
Ctrl+Alt + keypad Add/Subtract retains its existing number-editing behavior.

The original shortcut adjusts the global setting even if a file's fill-column
currently supplies a different effective boundary. With global 91 and modeline
22, a hidden marker's first press keeps 22; the next increase uses 92. Ordinary
settings save/restart retains 92. Reopening the modeline file applies 22 again;
New uses the saved global boundary. These view changes leave document text,
selection, dirty state and text Undo/Redo intact, and work in read-only mode.

`original_document_controls` uses native key delivery with Num Lock off/on on
Windows, X11 and Wayland, and observes editor state through the real frame.
`original_boundary_settings_lifecycle` launches independent native processes for
normal settings import, explicit/exit save, restart, bounds and file variables.
`original_clear_document_process` and its Chinese variants exercise the shown
application's localized menu position, whole-document clear and Undo/Redo.
The existing guide/settings tests retain their assertions and deadlines.
