# Style profiles and unified color modes

Issue #305 deliberately improves the original application behavior: Settings →
Appearance → Color Mode has System, Light and Dark, controlling native chrome
and the editor together. Scheme selection and Ctrl+F12 style customization retain
the original workflows. The original two profile identities and files remain in
use; System selects an effective profile and does not introduce another file.

A new configuration defaults to System. Existing configurations without
`[wxnotepad] ColorMode` migrate their original `StyleTheme` to Light or Dark,
including an existing INI that omitted the default `StyleTheme=0`. `ColorMode`
uses System=0, Light=1, Dark=2 independently of the unchanged `StyleTheme` 0/1.
The explicit preference follows Save Settings Now / Save Settings On Exit;
ordinary desktop changes do not turn a System preference into a fixed mode.

Native appearance comes from pinned wxWidgets 3.3.4 `SetAppearance`. Its GTK
portal adapter follows `org.freedesktop.appearance/color-scheme`, shared by GTK
and KDE portal backends, independently of an application-forced appearance.
The editor reads native darkness only in System mode. External `GTK_THEME`
can prevent native changes; a rejected command reports the failure and retains
the effective mode. Native title bars and operating-system dialogs remain
subject to the platform's appearance support. High contrast uses temporary
system colors for editor readability and does not modify either user profile.

`tests/color_mode_process.py` checks the relocated application's native/editor
modes, persisted preference, unsaved New Window inheritance and document bytes.
Its `external-theme` scenario checks a real GTK_THEME refusal and unchanged
preference. The Windows `high-contrast` scenario is a manual VM check: first
select Night Sky manually, then run it through the documented `ci.py probe`
entry point with `--prebuilt-package --scenario high-contrast`. It checks GDI
and Direct2D body colors and actual selected glyph contrast in owned topmost
captures. It never enables or disables a system theme. Opaque high-contrast
selection uses the core's Base layer so the highlight stays beneath glyphs;
ordinary profiles retain the original translucent OverText selection.

On GTK, the native error alert is exposed to accessibility as `Error` even
though the application supplies its caption. The body explicitly says the
current desktop appearance prevents changing the color mode; the preference
and effective profile remain unchanged. Acceptance checks that exact body and
prior state. There is one native alert; no log suppression is needed.

The existing INI writer uses UTF-16 with a BOM and CRLF. Closing a child with
Save Settings On Exit disabled still performs the existing SaveSettings flag
lifecycle, which normalizes an LF-only input to CRLF. A retained Linux before/
after comparison changed only four line endings, with no preference or setting
change. The New Window fixture now starts in the canonical format and retains
its full byte-equality assertion.

If startup cannot establish the saved mode, the desired preference remains
saved while the editor uses the existing profile matching actual native
appearance. One clear refusal appears after the window is shown. This rendering
fallback does not turn the native app palette into an OS preference or overwrite
either custom profile. The packaged startup-refusal case independently checks
saved Dark with externally forced Light, its visible error, coherent Light
rendering and unchanged preference/profile bytes.

`packaged_color_mode_portal` runs the canonical package through real private
D-Bus Settings signals on X11 and Wayland. It always starts a nested private
session bus before publishing the fixture portal name. It checks live System
changes, fixed modes, return to the true cached OS preference, Find drafts and
focus, and Customize Schemes drafts across a desktop change. The modal close
cases preserve a Light 13pt opening profile and Dark 14pt active profile: Cancel
preserves both; Preview/OK stores Light 17pt only, keeps System Dark active, and
the next Light signal restores the saved 17pt style.

The [public Settings portal contract](https://github.com/flatpak/xdg-desktop-portal/blob/d9545dd05465c2a63c5364a58ac338d62d85e836/data/org.freedesktop.portal.Settings.xml)
uses `org.freedesktop.appearance/color-scheme` (0 no preference, 1 dark, 2 light).
The [GTK provider](https://github.com/flatpak/xdg-desktop-portal-gtk/blob/5409af76b4514e187bd2f29033fa0fadad54a5de/src/settings.c)
maps GNOME's desktop preference to it. The [KDE provider](https://github.com/KDE/xdg-desktop-portal-kde/blob/db316db2a530376862328c77a7f017c3fbf3e15d/src/settings.cpp)
derives the same value from its application palette and emits changes on palette
updates. Pinned wxWidgets consumes that shared frontend contract. Native GTK
X11/Wayland and the contract signals were exercised locally; a complete KDE
Plasma desktop/backend was not installed or run. KDE's preference source was
verified against the immutable provider source above.

The sections below document the preserved original profile behavior and its
reference evidence.

Reference: Notepad4 `89b8b36e0ee2c23f73be922315f17261ccfbbe1a`.
`tools/style_profiles.py` imports the original `EDITSTYLE` arrays and
`EditStyleX.h` keys, retaining grouped style IDs and unresolved style strings.
It also retains the exact distributed UTF-16LE Dark INI with its SHA-256 and
license notice. Regenerate with `--source <pinned Notepad4 checkout>`.

`OriginalSettings::fonts` is the active runtime profile. Its existing
`codeStyle`, `textStyle`, and `Scheme(language).defaultStyle/useCode` remain
the font/inheritance interface. `globalStyles` and each scheme's `tokenStyles`
use original INI keys. `GlobalStyleDefinitions()` and
`SyntaxStyleDefinitions(language)` provide stable keys, source defaults and
grouped token IDs for consumers. Enumerate the shared syntax catalog for
scheme selection; dialects resolve through `SyntaxSettingsLanguage`.

`SettingsStore::SwitchStyleTheme` selects `StyleTheme::Default` (0) or
`StyleTheme::Dark` (1). The original `[Styles] StyleTheme` belongs to the main
INI. Default styles belong to that INI, and Dark styles belong to its sibling
`Notepad4 DarkTheme.ini`. A missing user Dark file uses the distributed defaults
without creating a writable copy until styles change. The existing portable
and installed configuration discovery policy supplies the main INI location.

Selecting the current theme does nothing. A dirty style profile is saved before
changing theme, including when ordinary Save Settings On Exit is off. Omitted
`UseDefaultCodeStyle` keys retain the current lexer inheritance choice, as in
the original; other absent style strings use their original source defaults.
Explicitly empty styles remain empty. Saving merges supported fields and
preserves unavailable-language sections and unimplemented keys.
The original style loader reads complete INI sections, which retain surrounding
quotes. A quoted `Comment="fore:#123456"` therefore remains quoted in the style
model and renders through the original substring/numeric-prefix grammar;
`String=""` supplies no attributes and inherits the base style. The two existing
global font fields keep their established string-reader contract: remove outer
double quotes, retain enclosed spaces, and use their defaults for empty values.
The switch saves style metadata/profile changes only; unrelated dirty view/tool
preferences retain their ordinary save policy. As in the original, a failed
pre-switch save is reported while the requested theme still becomes active.

`ApplySyntaxStyles` reapplies fonts, global display styles and token styles
without resetting the lexer or document styling. The document's bytes,
encoding, selection, save point, history and folds remain owned by the existing
editor/document lifecycle. A scheme change uses `ApplySyntaxLanguage`, which
retains the same active profile. Pixel style sizes follow native DPI and zoom.
After changing the lexer, the pinned core's `ClearDocumentStyle` clears bytes
without rewinding its styled extent. The original's `StartStyling(0)` restarts
lazy styling so a loaded file paints its token colours. Style-only theme
changes do not clear or restart the document's styling.

The editor's fallback palette is separate from application chrome. On Windows,
the original uses `GetSysColor(COLOR_WINDOWTEXT/COLOR_WINDOW)`: ordinary Light
and Dark system appearance both give black text on white, while Night Sky high
contrast gives white text on black. wxMSW's dark-mode `GetColour` override would
instead supply a dark document background and is therefore bypassed for style
fallbacks. On GTK, the equivalent Default document fallback is explicitly
black/white; GTK's themed text-view colours follow `GTK_THEME` and must not
silently turn Default into Dark. Token, folding, list and caret colours derived
from the document style follow the selected profile. Explicit custom colours
and the original Dark profile override these fallbacks. Other native system
colour roles retain their platform values. In high contrast, GTK uses its actual
native Window/Text roles instead of the ordinary Default black/white fallback.
wxGTK exposes no dedicated high-contrast flag: native HighContrast theme names
and explicit GTK_THEME HighContrast variants identify that accessibility palette.
GTK_THEME can supply HighContrast CSS while gtk-theme-name still names Adwaita;
both inputs are read without changing either setting. The packaged GTK HC case
starts with unreadable saved white/white styles, checks the actual native role
override and unchanged profile bytes, and captures body/caret readability on
X11 and Wayland. It also records whether the native dark/inverse variant exists.

The independent Windows capture uses an owned original executable copy on a
named private desktop, direct owned-window messages, and no clipboard input.
`tests/reference_capture/capture_style_themes.py` records both profiles,
repeated selection, dirty inheritance, save-before-switch and restart. Original
records are retained under
`F:/wxnotepad-evidence/style-workflows-implementation-2026-11-23/263/original-02/`.

For a Default code font of 13.5pt/weight 600, text font of 16pt and C/C++
Default `size:+1.5`, the original observes:

| Stage | Default size | Weight | Fold ellipsis size | C/C++ comment foreground |
| --- | ---: | ---: | ---: | --- |
| Customized Default | 15pt | 600 | 11.5pt | `#123456`, italic |
| Dark | 11pt | 400 | 9pt | `#608060` |
| Dark selected again | 11pt | 400 | 9pt | `#608060` |
| Default after dirty Dark inheritance | 17.5pt | 400 | 14pt | `#123456`, italic |
| Dark after restart | 11pt | 400 | 9pt | `#608060` |

The dirty Dark switch writes Dark's `UseDefaultCodeStyle=0` and the old main
`StyleTheme=1` before loading Default. Every in-process snapshot retains the
same document bytes, reversed selection, clean save point and available Redo.

`tests/style_theme_process.py` exercises the actual bundled executable through
the existing process observer. It covers unconfigured startup, all three UI
languages, a missing user Dark file, repeated selection, independent restarts,
custom fractional font profiles, the actual inheritance menu, save-before-switch,
Save Settings On Exit, untouched settings and exact saved UTF-8 BOM/CRLF bytes.
The installed case runs the copied package under a genuinely read-only owned
`/opt` prefix with relocated `share/locale` and isolated writable XDG settings.
Its CTest registrations are `packaged_style_theme_lifecycle` and the Linux
`packaged_style_theme_installed`; both retain a 180-second guard.
