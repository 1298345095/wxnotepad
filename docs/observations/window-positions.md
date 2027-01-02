# Main-window positions

The behavior source is Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`:
`LoadSettings`, `SaveWindowPosition`, `ClearWindowPositionHistory`,
`SnapToDefaultPos`, and `CMD_COPYWINPOS` in `Notepad4.cpp`.
`tests/reference_capture/capture_window_positions.py` captures an independent owned original
process's native rectangles, INI and clipboard, including a copied-argument
launch. It verifies the recorded reference executable's SHA-256 before use.

Windows history and `/pos x,y,width,height,maximized` use normal outer-window
dimensions in physical pixels and `WINDOWPLACEMENT` workspace coordinates.
The startup adapter adds the selected monitor's work-area offset when setting
a screen-coordinate rectangle. It fits the rectangle to an available monitor's
work area, including when the recorded display has disappeared. Explicit startup
sizes remain physical pixels across synchronous Windows DPI changes. Startup
without history uses the primary work area. The default-position command uses
the current monitor's work area with the original fixed 16-pixel
inset, the smaller of the available width and height, and right/left toggling.
Editor client dimensions and DIP font/toolbar dimensions are separate.

X11 uses the same original resolution-section names and five-field `-pos`
syntax. GDK/wx outer rectangles and monitor work areas are in logical screen
units, so a scaled X11 desktop uses those units consistently. Native tests
compare the owned X11 window and its frame extents, rather than assuming the
editor client rectangle is the outer frame. The X11 test session supplies an
owned Openbox for actual maximize/minimize/work-area behavior.

When saving or copying an ordinary X11 position, read the native GDK frame extents.
The window manager can already have applied a resize while wx still reports
the previous GTK allocation; saving `GetRect()` in that interval writes stale
dimensions. The native position regression deliberately leaves that allocation
event queued, saves immediately, and verifies the actual outer dimensions.
Size-event capture retains the latest requested wx rectangle: a new-window
request issued before the WM completes a resize must inherit that request,
rather than replacing it with the previous native size. The existing
new-window process regression checks the exact transmitted normal size.

Wayland has no global window-position interface in the supported backend.
Copy Window Position is disabled, and Ctrl+Shift+K / Ctrl+Shift+P explain the
limitation in the status bar. Public position arguments still apply their size
and maximized state. Actual normal size and maximized state are retained in
`[wxnotepad Wayland Window]`; no fabricated coordinates are written, and
imported original resolution histories and generic coordinates are preserved.
Clear Position History removes the original resolution groups, Wayland size
history and the already-shared Run dialog width. A later explicit or exit save
can create a fresh record, as in the original. The next startup uses no-history
layout only while no subsequent save has created a record. The user explicitly
approved this original save lifecycle for #290.

Sticky Window Position first explicitly saves the current normal record, then
immediately writes `[Settings2] StickyWindowPosition`. Subsequent ordinary and
explicit saves retain that record. Fullscreen and minimized windows use the
last normal rectangle; maximizing retains normal dimensions and records its
maximized flag. Closing with exit saving disabled does not replace history.

Fullscreen Copy Window Position intentionally improves the pinned original:
the original copies its fullscreen rectangle (observed at 150% as
`/pos -11,-45,2582,1656,0`), while wxnotepad copies the cached ordinary rectangle
(`/pos 180,210,700,510,0` in the same sequence). The user explicitly approved
ordinary-position copying as an improvement for #290. Original fullscreen and
minimized INI persistence still retain the ordinary record.

## Advanced startup placement

Pinned `ParseCommandLineOption` and `InitInstance` also define the following
case-insensitive suffixed forms. Both `p` and `pos` prefixes work, with one
optional colon: `/p:rtm`, `/posRTM`, `-p:rtm` and `-posRTM` select the same
layout (slash prefixes are Windows-only). No separate suffix operand is used.

| Suffix | Result |
| --- | --- |
| `0`, `o` | Native system-default position and size; no saved maximization |
| `d`, `s` | Default right layout, with the fixed 16-pixel inset |
| `dl`, `sl` | Default left layout, with the fixed 16-pixel inset |
| `f` | Normal outer rectangle fills the primary work area; not maximized |
| `l`, `r` | Left or right half of the primary work area |
| `t`, `b` | Top or bottom half of the primary work area |
| `m` | Full work area with fixed margins |

Only `f/l/r/t/b/m` combine, in left-to-right order. `f` clears every alignment;
`l/r` replace the other horizontal alignment and clear `f`; `t/b` replace the
other vertical alignment and clear `f`. `m` preserves previous alignment and
selects `f` only when it is first. Once set, the margin survives subsequent
letters. Thus `lf` fills the area, `fl` selects its left half, `lr` selects its
right half, and `ml`/`lm` both select the left half with margins. Repeated letters
are permitted. `d/s/0/o` do not combine, except the exact `dl`/`sl` aliases.
There is no numeric margin range: outer edges use 8 pixels, center edges use
4 pixels; an aligned half loses 12 pixels and an unsplit axis loses 16.
These are physical pixels on Windows, GDK logical units on X11.

Advanced layouts use the primary work area even when the saved monitor hint
points elsewhere. They override saved maximization. The original right/bottom
half origins are `work.width/2` and `work.height/2`, without adding the work-area
origin; this detail is retained for taskbars occupying a left/top edge.
Default left/right layouts use the work-area origin and a height of
`work.height - 32`, with width `min(work.width - 32, work.height - 32)`.
System default passes all four native Windows creation coordinates as
`CW_USEDEFAULT`. wxWidgets 3.3.4 otherwise replaces a default size with its own
choice, so the frame uses two-phase creation for this native override.
X11 leaves initial system placement to its actual window manager.

`tests/data/advanced_placement_reference.json` records 28 independent original native
measurements at 150% DPI, including normal and outer rectangles, work area,
combination order and document length. The English process matrix exercises both
prefixes, optional colons, all aliases and those combinations. Focused Simplified
Chinese and Traditional Chinese cases check aliases and localized feedback.
Existing position, default-key, history, monitor-removal and new-window tests
retain their acceptance.

The isolated X11 monitor/history case adds overlapping RandR logical monitors
inside a 1600-pixel physical primary. GDK advertises the 1600-pixel primary work
area, while Openbox constrains a full-area request to the widest 1050-pixel
logical monitor. Native request and frame-extent captures establish these two
different observations. The multi-monitor tracer uses the default layout:
its primary x-coordinate is 616, versus 606 for the saved secondary, and its
rectangle fits the native WM bounds. It checks secondary sticky history,
primary startup override, and startup after logical-monitor removal. Full-area
outer geometry is checked on the ordinary X11 primary and real Windows displays.

Bare `/p` selects original default printing. In ordinary original startup `/pt`
is the top-half placement form. When the original's Notepad replacement action
is active, its entire P branch selects printing and `/pt` instead consumes an
ignored printer-name operand and requests a print dialog. That replacement
mode and command-line printing remain outside this ticket, under #333.

The original `Helpers.cpp::ParseCommaList` scans at most five Windows `wcstol`
decimal values and requires four successful conversions. It accepts commas or
whitespace between numbers and ignores the remainder after the fifth conversion.
A missing fifth value means ordinary state; any nonzero fifth value means
maximized. Windows `long` conversion saturates values outside its signed 32-bit
range. Nonpositive dimensions become `CW_USEDEFAULT`, and that sentinel in any
coordinate/dimension selects default placement. The already-delivered five-field
contract remains strict: signed-int
coordinates, positive signed-int width/height, maximized exactly `0` or `1`, and
no upper-edge integer overflow. `-pos:` and `-p:` also accept that existing
five-field operand. Bare `-p` is not claimed as a numeric placement alias.
Successive placement options use the last request; internal New Window/Restart
arguments retain their existing size, state, document and routing contracts.

Advanced startup does not disable Sticky Window Position. Saving while sticky
retains the frozen history; an ordinary later launch restores it. With sticky
disabled, ordinary Save Settings/exit policy determines whether the new layout
becomes history. Default-position shortcuts continue to operate on the current
monitor. Wayland requests the calculated size and shows localized feedback
that position and alignment are compositor-managed. System default leaves the
compositor's placement intact. Wayland histories continue to store only actual
normal size and maximized state, retaining imported coordinates unchanged.
