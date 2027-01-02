# FreeType overlay

This overlay copies `freetype` 2.15.0 from the project's pinned vcpkg baseline
`55836dcbce712804e23e1dc60eb53d19aee69668` and preserves its upstream archive,
integrity value, patches and build recipe.

Local port version 1 narrows `default-features` to `png` and `zlib`, removing
default `brotli` (WOFF2 web-font decompression and its ~120 KB static
dictionary) and `bzip2` (legacy `.pcf.bz2` X11 bitmap fonts). Both remain
available as explicit opt-in features.
