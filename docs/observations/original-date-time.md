# Original date/time insertion

Edit > Insert restores the nine date/time entries from Notepad4
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`. The menu labels, Ctrl+F5 short-form
shortcut and Ctrl+Shift+F5 long-form shortcut follow `src/Notepad4.rc`.
The commands remain enabled on read-only documents, matching the original
native routing; the original core decides the resulting edit and selection.

`Notepad4.cpp`'s local date, local datetime and UTC branches supply
`YYYY-MM-DD`, `YYYY-MM-DD HH:MM:SS` and `YYYY-MM-DDTHH:MM:SSZ` respectively.
Unix timestamp commands retain its unsigned conversion from 100ns ticks:
divide by 10,000,000 / 10,000 / 10 for seconds / milliseconds / microseconds,
or multiply by 100 for nanoseconds. Nanosecond output therefore ends in two
zeroes. Windows uses the original precise FILETIME clock and epoch offset.
Linux samples its system clock and truncates to the same 100ns tick boundary.

`Edit.cpp::EditInsertDateTime` supplies the two local time/date forms and
`[Settings2] DateTimeShort` / `DateTimeLong`. Windows retains its
`GetLocalTime`, `GetDateFormatEx` and `GetTimeFormatEx(TIME_NOSECONDS)` paths,
including user locale overrides. Custom templates use the original wide CRT
formatter. Windows local time follows the operating system timezone, including
when a process sets the CRT `TZ` variable.

Linux uses its POSIX `LC_TIME` locale and local timezone. Custom templates use
the host wide locale formatter. The default short date comes from `D_FMT`;
the long date is the date portion of `D_T_FMT`, removing time fields and their
unit suffixes. The default time retains `T_FMT`'s hour cycle and AM/PM marker
while omitting its seconds field. Linux and Windows locale databases can differ
in date order, weekday/month names, padding, punctuation and supported CRT
directives. These are host-locale results, while the three fixed formats and
timestamp unit conversions are shared. Missing Linux locales fall back to C.

All commands convert the generated Unicode text into the document's UTF-8
editing representation and call the pinned core's `SCI_REPLACESEL` once.
That core removes all selected ranges, inserts once at the main caret, then
collapses to one caret. Rectangular selections follow that same operation.
Save continues to use the existing selected file encoder and conversion warning.

The approved formatting seam accepts a fixed 100ns timestamp and local calendar
fields. `original_date_time_literals` checks independent literal expectations
for UTC-8 date rollover, the epoch, all four units and Unicode templates.
The same executable's `--chinese` fixture checks literal Chinese host-locale
default dates, time suffixes and month/weekday names when run with a private
`zh_CN.UTF-8` locale. Private UTF-8 locales also exercise `--norwegian` (nb_NO),
`--italian` (it_IT), `--croatian` (hr_HR), `--czech` (cs_CZ) and `--iso-date`
(en_DK and en_SE). These check the clock prefix, date punctuation, spacing
and removal of the ISO time separator and offset. The `--persian` fixture
(fa_IR and az_IR) checks that the long date retains its closing direction
marker. The `--tibetan` fixture (bo_CN and dz_BT) checks that both date forms
omit the label preceding the seconds. The ordinary CTest case fixes
`LC_ALL=C.UTF-8` on Linux.

`original_date_time_insertion` drives all nine native menu entries and the two
native shortcuts, checking independently sampled clock intervals. It also checks
empty, reversed, multiple and rectangular selections, UTF-8 caret positions,
read-only protection and grouped Undo/Redo. Actual Open/Save commands produce
independently expected UTF-8, UTF-16LE and CP936 disk bytes, including Undo/Redo
saves and cancellation of an unrepresentable CP936 insertion.
`original_date_time_settings` launches separate application processes and checks
both imported fields, missing/empty/quoted defaults, the original UTF-16 input
limit and load-only preservation after explicit and exit saving.

Edit > Special > Update Timestamps (Shift+F5) restores the separate
`EditUpdateTimestampMatchTemplate` operation. It reads `[Settings2] TimeStamp`
at invocation, uses the first `|` to separate the find expression from the
time format, and trims ASCII spaces from both parts. The original default is
`\$Date:[^\$]+\$ | $Date: %Y/%m/%d %H:%M:%S $`. Blank values, missing separators
and empty parts silently leave the document unchanged. Templates are bounded
to the original 255 UTF-16 units after the original INI quote handling.

This command uses the original built-in, case-insensitive legacy regex syntax:
parenthesized groups use `\(...\)`, with replacement captures such as `\1`.
It leaves the user's ordinary Find/Replace request and history intact. With no
selection it processes the whole document. With selected text it processes only
the main stream range; reverse selection becomes forward after replacement,
and multiple selections collapse to the main replacement range. Rectangles
show the original warning without edits. Read-only documents remain protected.
Changed text is one Undo group, and Undo restores the original directed ranges
and save point. No command invocation saves the document or changes file times.
The current encoding and its existing save-loss confirmation continue to apply.

Two observed original differences are explicitly approved for this command.
First, the pinned Windows original terminates with `0xC0000409` for `%Q` or a
lone `%`. A real formatter failure now shows localized invalid-format feedback
and preserves text, directed selections, save point and Undo/Redo. Successful
formatting retains each native formatter's semantics: Linux `%Q` and lone `%`
produce literal `%Q` and `%`, as confirmed through the actual native menu and
saved bytes. Weekday/month names and supported directives can differ by native
locale and platform. Second, the original marks byte-identical replacements
dirty and adds Undo history. The approved behavior retains the shared editor
engine's no-op rule: identical replacement bytes preserve current saved/dirty
state and history, without a new Undo entry.

`original_update_timestamps` and its Simplified/Traditional Chinese variants
drive the actual menu and Shift+F5, using independently observed original
selection/template literals, sampled local time, independent UTF-8/UTF-16LE/
CP936 saved bytes and the existing encoding-loss choices. The pinned-original
observations and the approved menu-list candidate comparison are retained in
the external #352 evidence for the 2026-12-04 startup-tools batch.
