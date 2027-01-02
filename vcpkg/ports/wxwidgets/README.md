# Editor dependency profile

This overlay uses the fixed wxWidgets 3.4.0 release, port version 1. It builds on the port from
vcpkg baseline `55836dcbce712804e23e1dc60eb53d19aee69668` and applies the
trimmed editor dependency profile across both Windows and Linux:

- Disables JPEG, TIFF, WebP, wxRegEx, Expat, OpenGL (`wxGLCanvas`),
  `wxWebRequest` (curl/OpenSSL), `wxProtocol`/`wxURL`/`wxFS_INET`, and removes
  their package dependencies (`curl`, `expat`, `libjpeg-turbo`, `libsm`,
  `libwebp`, `opengl`, `pcre2`, `tiff`). The application's regular-expression
  commands use the pinned Notepad4 core, including its standalone Boost.Regex
  engine, rather than wxRegEx, and Linux window routing uses `wx::net` sockets
  and IPC (`wxUSE_SOCKETS`/`wxUSE_IPC`) without `wxWebRequest`.
- Disables unused independent wxWidgets sub-libraries on all platforms:
  `wxAUI`, `wxHTML`, `wxPropertyGrid`, `wxRibbon`, `wxRichText`, `wxXRC` (and
  `wxrc`), `wxXML`, `wxQA` (`wxUSE_DEBUGREPORT`), and `wxGL`.
- Disables the unused wxGrid, wxDataViewCtrl/wxTreeListCtrl and Doc/View/MDI
  frameworks. The application owns its document model, uses one document per
  top-level window, and does not use those controls. wxGridSizer is a layout
  class, independent of the disabled wxGrid table control.
- Removes unused core/base implementations:
  - GIF, PCX, TGA, IFF and PNM image codecs and animation controls.
  - Calendar/date/time pickers, wxFindReplaceDialog, wizards, splash screens,
    joysticks, wxSearchCtrl, rich tooltips, and (on Windows) ActiveX containers.
  - SVG file-export drawing and AFM PostScript font metrics. SVG artwork still
    uses NanoSVG. Windows also disables PostScript printing; Linux keeps
    `wxUSE_POSTSCRIPT` enabled because wxGTK's fallback `wxNativePrintFactory`
    references `wxPostScript*` classes before `wxGtkPrintFactory` registers.
  - ZIP/TAR streams and archive virtual filesystems. Ordinary file streams and
    zlib remain available for PNG artwork and compressed compatibility tables.
  - On Linux, disables `wxUSE_APPINDICATOR`, `wxUSE_TASKBARICON` (the editor
    uses GIO StatusNotifierItem directly on Linux), and `wxUSE_DETECT_SM`
    (removes the `libsm`/`libice` X11 session-manager probe dependency).

Native ListCtrl/TreeCtrl, book controls, standard dialogs, PNG/ICO/XPM/SVG art,
accessibility, IME, clipboard, drag/drop, file watching, sockets/IPC and both
rendering technologies remain available. All toolbar images and application
icon sizes remain available, including artwork reserved for future commands.
The wxWidgets archive reference, integrity value and upstream patches are
preserved.

`deps_retained_capabilities` verifies the disabled options against the selected
deps' actual headers when `WXNOTEPAD_VERIFY_TRIMMED_DEPS=ON`. It also creates native
controls and printing/page-setup objects, round-trips zlib and PNG, rasterizes
SVG/XPM artwork and loads the application's Windows icon resource. The ordinary
native suites continue to exercise the editor's dialogs, printing and input.

Both Windows and Linux disable wxSTC. The overlay no longer fetches or copies
wxWidgets' Scintilla/Lexilla submodules, and its deps license collection covers
wxWidgets itself. The application continues to build the separately pinned
Notepad4 core and retains its Scintilla/Notepad4 notices in `licenses/`.
wxSTC was not linked into the application or included in its distribution;
this change reduces deps downloads, compilation and installed deps size.

Linux retains upstream `wayland-static-xdg-shell.patch`, which gives
wxWidgets' private xdg-shell protocol objects distinct C symbols so they can
link with static GDK. The wire protocol names and dynamic Wayland
system-library boundary are unchanged.

The 3.4.0 release retains the upstream MSW file-watcher fixes
(`53e793af35`, `0b744dd44c`, `06ffddba79`; upstream issues
[22381](https://github.com/wxWidgets/wxWidgets/issues/22381) and
[26866](https://github.com/wxWidgets/wxWidgets/pull/26866)) and upstream
wxCheckBox owner-draw state fix (`1374bbe5ac`, upstream issue
[27305](https://github.com/wxWidgets/wxWidgets/issues/27305)). The optional
sound and webview feature metadata follow upstream `3.4.0#1` (`sdl3`,
`sdl3.patch`, and `webview2-sdk`).

`vcpkg-configuration.json` selects `vcpkg/ports` automatically for local
dependency builds from the repository root (or pass
`--overlay-ports=<repository>/vcpkg/ports` explicitly). CI already selects
that directory and includes it in the dependency cache key. Existing installed
deps change only when rebuilt with the overlay.
