# Syntax dialog content

The comparison uses Notepad4 commit
`89b8b36e0ee2c23f73be922315f17261ccfbbe1a`, its `IDD_STYLECONFIG` and
`IDD_STYLESELECT` templates, and ordinary Windows desktop captures at 144 DPI.
The default English trees have identical captions, hierarchy and order: 1,518
customization entries and 114 chooser entries, including group nodes. Localized
scheme captions intentionally use the application's existing translations.

The customization dialog restores the original Info group, emphasized title,
Styles icon, complete style-format grammar, copy/drag instructions, and previous
and next bitmap buttons. The initial tree retains the leading Global Styles
entry when a text document is selected. Filename-extension editing and the
built-in defaults remain separate fields.

Both button rows use a shared minimum height from the native controls and the
original dialog units. Their outer edges align with the style fields when the
dialog is resized. The acceptance buttons retain wx's platform order, default
button and keyboard setup, with their spacing supplied by the common footer.
The `native_syntax_dialog_buttons_*` cases check initial layout, visible color
swatches and enlargement in all three languages, including GTK 1x and 2x scale.

Both dialogs show file and folder icons. Windows resolves file icons from the
first configured extension through the Shell, as the pinned original does;
other platforms use toolkit file and folder artwork. The private bitmap bundles
own their copied icons and retain DPI variants. Embedded original artwork and
hashes are recorded in `src/app/artwork/syntax-dialogs/NOTICE.txt`.
The trees enable `wxTR_TWIST_BUTTONS`, which selects native Windows themed
expand/collapse arrows; other platforms retain their native tree appearance.

Editing `fore:` or `back:` updates the corresponding button's color swatch.
Absent or invalid colors leave the swatch empty, and disabled controls do not
show a color. Dragging a style onto another style copies its raw properties
without editing the document or applying a preview. Scheme/group drops do not
copy properties. Cancel restores the existing transaction backup.

Preview continues to apply settings temporarily to the current document;
Cancel restores its styles. The help describes that existing behavior rather
than copying the original's misleading claim that Preview applies no changes.
Import, export, favorites, defaults, extension selection and persistence retain
their existing acceptance tests.

The `native_syntax_dialog_*` regressions open the real public menu commands in
English, Simplified Chinese and Traditional Chinese. They check complete trees
and visible content, raw color previews, actual mouse drag-copy, and cancellation
without document or undo changes. The existing chooser, customization, keyboard,
resizing, rendering-backend and other-window RTL regressions are retained.
Local runs use the entry points in [../ci.md](../ci.md), selecting only these
affected tests.
