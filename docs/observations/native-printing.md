# Native printing

File → Page Setup controls the paper and orientation, margins, header, footer,
color mode and print zoom. The print-related INI keys use the original numbers.
Margins are in hundredths of a millimeter in metric locales and thousandths of an
inch in US measurement locales. The first setup or confirmed print supplies the
original default margins if any margin is missing. Settings are written through
Save Settings Now or Save Settings On Exit. Printer and driver choices stay in
memory.

File → Print or Ctrl+P sends the current editor buffer to the native print system.
It does not save the document. With a live selection, the original prints the
intersecting lines, including text before and after partial-line endpoints. This
also applies when the native dialog shows **All pages**. Clear the selection to
print the whole buffer. A requested page range keeps the page numbers from the
pagination of the chosen buffer or selection.

A whole-line selection of an empty line prints that line alone. With multiple
stream selections, printing uses the main range. If the main range is an empty
caret, the first nonempty range in selection order supplies the lines to print.

The Windows dialog uses the same common Print dialog as Notepad4. Printing uses
its GDI device context regardless of the editor's GDI or DirectWrite setting. On
Linux, GTK provides the print dialog and Cairo/Pango printer context. wxnotepad
uses the pinned Scintilla print layout, with the current syntax styles and the
printer's metrics. Titles and footers use the global text font at the original
printer cell heights, independently of body print zoom, with one-device-pixel
black rules.

Long physical lines continue across pages without counting already printed rows
again. The pinned original printed only 456 of 1,000 ordered markers in the
14,000-byte fixture; wxnotepad prints all 1,000. This is an intentional repair of
the original printing defect and can add pages previously lost to that defect.

## Windows replacement startup printing

Only the `/z <notepad.exe>` replacement context interprets the print verbs:

```text
/z <notepad.exe> /p <file>
/z <notepad.exe> /pt <file> <printer>
/z <notepad.exe> /pt <file> <printer> "" ""
```

`/p` uses the default queue. `/pt` requires exactly two or four operands: the
first two are always the file and exact queue name, and the optional final pair
is consumed as opaque compatibility metadata. Either metadata operand may be
empty. Missing operands, three or more than four operands, and unavailable queues
end the request with an error; no queue or operand fallback is attempted.
`/pt` selects only the job queue; Windows' manage-default-printer policy still
applies and may change the default printer.

The target must already exist and be readable. A readable empty file is valid;
a missing or unreadable file ends the request without creating a document or
printing another buffer. Printing reads the file from disk in a separate window,
independent of `/r`, Reuse Window and Single File Instance. That print window also
does not receive ordinary open requests. `/c` does not import clipboard contents
and `/b` does not start Paste Board for a print request. Source-format options may
precede the print verb, and saved page setup, headers/footers, zoom and color mode
use the existing print pipeline. Successful printing closes the print window;
native print failures retain the loaded window and use the existing Print error.
Cancelling the PDF driver's Save dialog can report a print failure when the
driver fails to start the document. Ordinary `/p` placement, UI printing and GTK
printing keep their existing paths.

The bundled static GTK SDK builds the configured print backends into GTK itself
so the dialog and backends use a single GObject registry.

`original_printing` is the native CTest case. On GTK it drives the native dialog
and uses only the virtual File backend. Set `WXNOTEPAD_PRINT_TEST_OUTPUT_DIR` to an
existing directory for a run to retain `whole.pdf`, `page2.pdf`,
`all-with-selection.pdf`, `empty-line.pdf`, `secondary.pdf`,
`styled-wrap.pdf` (125% color), `selected-wrap.pdf`
(selection within one wrapped physical line), and
`monochrome-wrap.pdf` (150%, Black on white). Verify the text, color and size with
Poppler’s `pdftotext` and `pdftohtml`:

```text
python -X utf8 tests/reference_capture/verify_print_pdfs.py whole.pdf all-with-selection.pdf page2.pdf --empty-line empty-line.pdf --secondary secondary.pdf --wrapped styled-wrap.pdf --wrapped-selection selected-wrap.pdf --monochrome monochrome-wrap.pdf
```

The verifier compares the ordered markers and footer of the requested page with
the corresponding whole-document page. It also requires all 1,000 markers when
the selection covers only part of the wrapped line. On Windows, use the scoped
`tests/reference_capture/capture_wx_printing.py` test fixture with the
`printing.exe` test target and a visible, selected Microsoft Print to PDF device.
Use the documented `ci.py probe` or `ci.py test` entry points. The counterpart
tests never send jobs to physical printers.
