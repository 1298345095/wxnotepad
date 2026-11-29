# Delivered native menu map

The relative order follows Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`,
`src/Notepad4.rc`, restricted to delivered commands. Separators divide the
original command groups. Shortcut labels describe the application's existing
bindings; relocating an item retains its handler and update-UI state.

The editor popup is available by right-click, the keyboard menu key and
Shift+F10. Its original groups are Undo / Redo; Cut / Copy / Paste / Delete;
Select All; Toggle Fold; Open. Toggle Fold shares View → Toggle Folds → Current
Block, and Open shares Tools → Action on Selection → Open File, Folder, Link,
etc. An existing selection keeps its endpoints and direction on right-click,
including a click outside that selection. An empty selection moves to the
hit-tested position. Keyboard invocation uses the current caret.

Tools → Action on Selection also contains the original Calculate Expression
command after Custom Action 2, separated from the launch actions. Its JavaScript,
result selection, platform engine and history behavior are recorded in
[Calculate Expression](observations/calculate-expression.md).

```text
File
  New; New Window; Open; Open As GBK; Open As UTF-16LE
  Save; Save As; Save Backup; Save Copy; Save with Original Time
  File Mode > Read Only Mode
  Revert (F5)
  Reload > As UTF-8 (Shift+F8); As ANSI (Ctrl+Shift+A); As OEM (Ctrl+Shift+O); separator; Default Encoding (Ctrl+Alt+F); With Encoding (F8)
  Line Endings > Windows (CR+LF); Unix/macOS (LF); Classic Mac OS (CR); Default
  Page Setup; Print (Ctrl+P)
  Update File Time
  Recent (History) (Alt+H)
Edit
  Undo; Redo
  Cut; Copy; Paste; Swap
  Clear Clipboard
  Copy to Clipboard > File Name; File Name and Ext.; Full Path Name; Copy All; Copy Add; Copy as RTF
  Selection
    Duplicate
    Toggle Line Comment; Toggle Block Comment; Indent; Unindent
    Strip Trailing Blanks; Strip First Character; Strip Last Character; Strip Leading Blanks
    Merge Blank Lines; Remove Blank Lines; Merge Duplicate Lines; Remove Duplicate Lines
    Pad With Spaces; Compress Whitespace
  Enclose Selection > With; HTML/XML Tag; Triple Single Quotes; Triple Double Quotes; Triple Backticks
  Lines
    Move Up; Move Down; Transpose
    Sort Lines; Modify Lines; Align Lines
    Duplicate Line; Cut Line; Copy Line; Delete Line
    Join Lines; Split Lines; Column Wrap; Join Paragraphs
  Convert
    Upper Case; Lower Case; Invert Case; Title Case; Sentence Case
    Tabify Selection; Untabify Selection; Tabify Indent; Untabify Indent
    To Hexadecimal; To Decimal; To Binary; To Octet
    Escape HTML/XML Chars; Unescape HTML/XML Chars
    URL Encode; URL Component Encode; URL Decode
  Insert
    HTML/XML Tag; New GUID; Unicode Control Character
    File Name; File Name and Extension; Full Path Name
    Current Date; Current Date Time; UTC Date Time; Unix Timestamp
    Other Timestamps > Millisecond; Microsecond; Nanosecond
    Time/Date (Short Form); Time/Date (Long Form)
    Encoding Identifier; Script Shebang Line
  Special > Complete Word (Alt+/); Character to Hex; Hex to Character; Escape C Chars; Unescape C Chars
Search
  Find; Save Find Text (Alt+F3); Find Next; Find Previous; Replace; Replace Next (F4)
  Find Matching Brace; Select to Matching Brace; Select Lines in Current Block
  Select to Next; Select to Previous
  Bookmarks > Toggle; Goto Next; Goto Previous; Select All; Clear All
  Goto
    Goto Line
    Goto Block Start; Goto Block End; Goto Previous Block; Goto Next Block
    Goto Previous Sibling Block; Goto Next Sibling Block
    Goto Selection Start; Goto Selection End
View
  Caret Style
  Word Wrap; Long Line Marker; Indentation Guides
  Show Whitespace; Show Line Endings; Show Wrap Symbols
  Show CallTip > Off; RGBA; ARGB; BGRA; ABGR
  Visual Brace Matching; Highlight Current Block; Highlight Current Line; Mark Occurrences
  Line Numbers; Bookmark Margin; Change History Marker
  Show Code Folding
  Toggle Folds > Default Levels; All Levels; Current Block; Current Level; Levels 1–10
  Zoom > Zoom In; Zoom Out; Zoom Level; Reset Zoom
  Toggle Full Screen (F11; Esc exits after dismissing any active completion list or CallTip)
Scheme
  Automatic; delivered syntax schemes
Settings
  Insert Tabs as Spaces; Tab Settings; Long Line Settings; Auto Completion Settings; Auto Completion Ignore Case; Auto Indent
  Select and Edit Options
    Enable Multiple Selection; Copy Selection As Find Text; Copy Paste Buffer As Find Text
    Undo Redo Remember Selection
    Line Selection Mode > None; Visual Studio; Old Visual Studio; Normal
  Appearance
    Show Menu (Alt+F11); Show Statusbar (Shift+F11)
    Full Screen Mode > On Startup; Hide Title
    Scroll Past Last Line; Auto-Shrink Horizontal Scrollbar
  File Change Notification (Alt+F5)
  Other Settings > Remember Search Options; Remember Recent Files
  Advanced Settings > Rendering Technology > Legacy GDI; Direct2D (Windows)
  Save Settings On Exit; Save Settings Now
```

The settings persistence entries and find-text preferences appear when the frame
has an application settings store. Opening the menu does not save preferences.

wxnotepad retains these specific placements:

- Explicit Open As GBK and UTF-16LE stay next to Open in File.
- The delivered HTML/XML escapes and URL conversions originate from original
  context actions. They remain in Convert, after case/tab/radix conversion.
- HTML/XML Tag intentionally appears in both Enclose Selection and Insert.
- Automatic and the currently delivered syntax choices occupy Scheme directly.
- Auto Indent stays next to tab and long-line preferences in Settings.
- Auto-Shrink Horizontal Scrollbar occupies Settings > Appearance.
- View > Toggle Folds retains Shift+Alt+D for Default Levels, Shift+Alt+A for
  All Levels, Alt+C for Current Block, and Alt+1 through Alt+9 for those levels.
- Goto Selection Start/End now have visible entries at the original Goto positions,
  retaining Ctrl+Shift+Comma and Ctrl+Shift+Period.
- Tools > Web Tools exposes CSS/JS/JSON Compress and Pretty in their original
  order; only schemes carrying the original CodePretty capability enable them.
- Tools > Text Transliteration places Chinese Traditional to Simplified and
  Chinese Simplified to Traditional between the width and Japanese kana groups.
  These convert document selections independently of UI Language. See
  [Chinese conversion rules and platform capabilities](chinese-conversion.md).
- Tools > Text Transliteration exposes Halfwidth Form to Fullwidth, Fullwidth
  Form to Halfwidth, Japanese Katakana to Hiragana and Japanese Hiragana to
  Katakana, in the original groups between Base64 and Web Tools.
