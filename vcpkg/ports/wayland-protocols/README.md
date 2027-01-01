# wayland-protocols overlay

This overlay vendors upstream `wayland-protocols` `1.49#1` verbatim from
`microsoft/vcpkg` commit `a3aa8b347b`.

In the pinned baseline `55836dcbce`, `wayland-protocols` `1.50` fails archive
SHA-512 validation because freedesktop GitLab regenerated the `1.50` tarball.
Using a manifest `overrides` entry to select `1.49#1` from the registry fails in
CI because `.github/actions/dependencies/action.yml` checks out `vcpkg` as a
shallow clone without earlier port git trees. Keeping `1.49#1` as an overlay
port preserves shallow CI checkouts and reproducible downloads until the pinned
vcpkg baseline ships a fixed `wayland-protocols` archive checksum.
