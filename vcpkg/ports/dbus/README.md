# D-Bus overlay

This overlay copies `dbus` 1.16.6 from the project's pinned vcpkg baseline
`55836dcbce712804e23e1dc60eb53d19aee69668` and preserves its upstream archive,
integrity value, patches and build recipe.

Local port version 1 removes the optional `systemd` feature from
`default-features` so Linux dependency builds do not pull in `libsystemd` and
its transitive stack (`libmount`, `zstd`, `libxcrypt`, `lz4`, `libcap`,
`vcpkg-get-python-packages`). The application's Linux AT-SPI and D-Bus usage
only needs the client library interface; `systemd` remains available as an
explicit opt-in feature.
