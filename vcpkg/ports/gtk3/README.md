# GTK3 overlay

This overlay copies GTK3 3.24.52#2 from the project's pinned vcpkg baseline
`d186940b2f0c4e8e5b4ff804af57d2a26fbfa091`. Local port version 3 adds
`gtk3-pathbar-button-cancellation.patch`; the upstream archive, integrity value,
features, dependencies and existing build patches are preserved.

Local port version 4 compiles the configured GTK print backends into the static
Linux GTK library. Building separate modules against static GTK and GLib gives the
print dialog and the modules independent GType registries. The printer list then
stays empty even with the packaged File module present. Built-in backends reuse the
same registry and no longer depend on a deps module path. Shared GTK builds keep
upstream module loading and the configured backends and their dependencies are
unchanged.

Local port version 5 narrows GTK3's `gdk-pixbuf` dependency (host and target) to
`png` only (`default-features: false`), paired with the matching root `vcpkg.json`
declaration so vcpkg omits the built-in JPEG and TIFF loaders and their
`libjpeg-turbo` / `tiff` dependencies. Application artwork and GTK resources use
PNG and SVG.

An asynchronous symbolic-icon query can outlive an individual pathbar button in
the native file chooser. The patch cancels that request at button destruction,
before child images are destroyed, and retains the cancellation token until its
button-side cleanup. Normal completion releases that extra reference. Existing
parent cancellation order and lifetime semantics are preserved.

`vcpkg-configuration.json` selects `vcpkg/ports` for local and CI dependency
installs, and CI also passes `--overlay-ports` explicitly and includes the
overlay in its binary-cache inputs. Existing installed deps remain unchanged
until rebuilt with `vcpkg/ports`.

The captured failure is the GTK `set_button_image_get_info_cb` path. Related
upstream history: <https://github.com/GNOME/gtk/commit/559d32420c21a5888d0cc37169157e91780b6c9d5f>.
Remove the overlay after adopting an upstream GTK port that includes equivalent
per-button cancellation and token ownership.
