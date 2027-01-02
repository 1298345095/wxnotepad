# Delivered native menu map

The relative order follows Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`,
`src/Notepad4.rc`, restricted to delivered commands. Separators divide the
original command groups. Shortcut labels describe the application's existing
bindings; relocating an item retains its handler and update-UI state. Help is
deferred. This map summarizes the delivered groups; it does not add placeholders
for undelivered original commands.

The editor popup is available by right-click, the keyboard menu key and
Shift+F10. Its original groups are Undo / Redo; Cut / Copy / Paste / Delete;
Select All; Toggle Fold; Open. Toggle Fold shares View → Toggle Folds → Current
Block, and Open shares Tools → Action on Selection → Open File, Folder, Link,
etc. An existing selection keeps its endpoints and direction on right-click,
including a click outside that selection. An empty selection moves to the
hit-tested position. Keyboard invocation uses the current caret.

Tools → Action on Selection also contains the original Calculate Expression
command after Open Containing Folder, separated from the launch actions. Its
JavaScript, result selection, platform engine and history behavior are recorded in
[Calculate Expression](observations/calculate-expression.md).

```text
File
  New; New Window; Open; Open As > GBK; UTF-16LE; Windows-1252; DOS-437
  Save; Save As; Save Backup; Save Copy; Save with Original Time
  File Mode > Read Only File; Read Only Mode
  Revert (F5)
  Reload > As UTF-8 (Shift+F8); As ANSI (Ctrl+Shift+A); As OEM (Ctrl+Shift+O); separator; Default Encoding (Ctrl+Alt+F); With Encoding (F8)
  Encoding > ANSI; UTF-8; UTF-8 BOM; UTF-16LE BOM; UTF-16BE BOM; More; Default
  Line Endings > Windows (CR+LF); Unix/macOS (LF); Classic Mac OS (CR); Default
  Page Setup; Print (Ctrl+P)
  Open Containing Folder; Update File Time
  Favorites > Open Favorites; Add Current File; Manage
  Recent (History) (Alt+H)
  Exit
Edit
  Undo; Redo
  Cut; Copy; Paste; Delete; Select All; Swap
  Clear Document; Clear Clipboard
  Copy to Clipboard > File Name; File Name and Ext.; Full Path Name; Copy All; Copy Add; Copy as RTF; Window Position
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
  Insert
    Complete Word (Alt+/)
    HTML/XML Tag; New GUID; Unicode Control Character
    File Name; File Name and Extension; Full Path Name
    Current Date; Current Date Time; UTC Date Time; Unix Timestamp
    Other Timestamps > Millisecond; Microsecond; Nanosecond
    Time/Date (Short Form); Time/Date (Long Form)
    Encoding Identifier; Script Shebang Line
  Special > Character to Hex; Hex to Character; Show Hex Code; Show Character Info; Escape C Chars; Unescape C Chars; Update Timestamps (Shift+F5)
Search
  Find; Save Find Text (Alt+F3); Find Next; Find Previous; Replace; Replace Next (F4)
  Find Matching Brace; Select to Matching Brace; Select Word; Select Lines (Expand Selection); Select Lines in Current Block
  Select to Document Start; Select to Document End; Select to Next; Select to Previous
  Bookmarks > Toggle; Goto Next; Goto Previous; Select All; Clear All
  Goto
    Goto Line
    Goto Block Start; Goto Block End; Goto Previous Block; Goto Next Block
    Goto Previous Sibling Block; Goto Next Sibling Block
    Goto Selection Start; Goto Selection End
View
  Default Code Font; Default Text Font
  Caret Style
  Word Wrap; Long Line Marker; Indentation Guides
  Show Whitespace; Show Line Endings; Show Wrap Symbols; Unicode Control Character
  Visual Brace Matching; Highlight Current Block; Highlight Current Line; Mark Occurrences
  Show CallTip > Off; RGBA; ARGB; BGRA; ABGR
  Line Numbers; Bookmark Margin; Change History Marker
  Show Code Folding
  Toggle Folds > Default Levels; All Levels; Current Block; Current Level; Levels 1–10
  Zoom > Zoom In; Zoom Out; Zoom Level; Reset Zoom
  Toggle Full Screen (F11; Esc exits after dismissing any active completion list or CallTip)
Scheme
  Syntax Scheme (F12); Customize Schemes (Ctrl+F12); Favorite Schemes
  Use Default Code Style (Shift+F12)
  Automatic
  Text File > Text File; 2nd Text File
  CSV File
  CSS Style Sheet > CSS Style Sheet; SCSS Style Sheet; Less Style Sheet; HSS Style Sheet
  JavaScript > JavaScript; JavaScript JSX; TypeScript; TypeScript TSX
  Web Source Code > Web Source Code; PHP Page; JSP Page; JSP XML; ASP.NET (C#); ASP.NET (VB.NET); ASP (VBScript); ASP (JScript); Apache Config
  Markdown > GitHub GFM; GitLab GLFM; Pandoc
  Math > Mathematica; MATLAB; Octave; Scilab
  Shell Script > Shell Script; C Shell; M4 Macro
  Visual Basic > Visual Basic; VBA / VB 6.0; VBScript
  XML Document > XML Document; XML Schema; XSLT Stylesheet; XML DTD; Property List; SVG Document
Settings
  Insert Tabs as Spaces; Tab Settings; Word Wrap Settings; Long Line Settings; Auto Completion Settings; Auto Completion Ignore Case; Auto Indent
  Select and Edit Options
    Enable Multiple Selection; Copy Selection As Find Text; Copy Paste Buffer As Find Text
    Undo Redo Remember Selection
    Line Selection Mode > None; Visual Studio; Old Visual Studio; Normal
  Appearance
    Color Mode > System; Light; Dark
    Show Menu (Alt+F11); Show Toolbar (Ctrl+F11); Customize Toolbar; Auto Scale Toolbar; Use Large Toolbar; Show Statusbar (Shift+F11)
    Full Screen Mode > On Startup; Hide Title
    Scroll Past Last Line; Auto-Shrink Horizontal Scrollbar
    Language > System Language; English; Simplified Chinese; Traditional Chinese
  Window Options > Always On Top; Reuse Window; Sticky Window Position; Clear Position History
  Window Title Display > File Name Only; File Name and Directory; Full Path Name; Text Excerpt
  Single File Instance
  File Change Notification (Alt+F5)
  AutoSave Settings
  Extra Esc Key Function > None; Minimize wxnotepad; Exit wxnotepad
  Other Settings > Remember Recent Files; Remember Search Options
  Advanced Settings
    Rendering Technology > Legacy GDI; Direct2D (Windows)
    Font Quality > Default; None; Standard; ClearType (Windows)
    RTL Layout (GDI) > Edit Window; Other Window (Windows)
    RTL Layout > Other Window (Linux)
    Bidirectional (Direct2D) > None; Left to Right; Right to Left (Windows)
    Bidirectional > None; Left to Right; Right to Left (Linux)
    Use Inline IME (Windows)
    System Integration (Windows)
    Open wxnotepad.ini
  Save Settings On Exit; Save Settings Now
Tools
  Save Before Running Tools
  Run as Administrator (Windows); Restart; Open in New Window (Alt+0)
  Execute Document; Open Document With; Run Command
  Action on Selection
    Open File, Folder, Link, etc.; Open Containing Folder
    Calculate Expression
    Search with Google; Search with Bing; Search on Wikipedia
    Custom Action 1; Custom Action 2
  Base64 > Standard Encode; URL Safe Encode; Encode as HTML Embedded Image; Decode; Decode as Hex
  Text Transliteration
    Halfwidth Form to Fullwidth; Fullwidth Form to Halfwidth
    Chinese Traditional to Simplified; Chinese Simplified to Traditional
    Japanese Katakana to Hiragana; Japanese Hiragana to Katakana
  Web Tools
    CSS/JS/JSON Compress; CSS/JS/JSON Pretty
    Evaluate JS Expression; Escape HTML/XML Chars; Unescape HTML/XML Chars
    URL Encode; URL Component Encode; URL Decode
```

The settings persistence entries and find-text preferences appear when the frame
has an application settings store. Opening the menu does not save preferences.

wxnotepad retains these specific placements:

- The explicit Open As encoding submenu stays next to Open in File.
- Edit > Convert retains the original case, tab and radix groups. HTML/XML
  escapes follow Evaluate JS Expression in Tools > Web Tools; a separator starts
  the URL conversion group.
- HTML/XML Tag intentionally appears in both Enclose Selection and Insert.
- Automatic precedes the original quick choices. CSV File follows Text File;
  the nine original families retain their fixed submenu order and menu-specific
  captions. Other schemes are selected through Syntax Scheme (F12), rather than
  appended to the menu. The full chooser retains all 89 base schemes; those
  choices and the 39 quick choices together expose all 113 catalog entries.
- Settings > Appearance > Color Mode retains the approved System/Light/Dark
  design in place of the original manual theme selection.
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
