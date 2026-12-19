# Packaging

Distribution packages built from this repository. See [ARCHITECTURE.md](../ARCHITECTURE.md#packages).
For Nix and NixOS, see [Nix packaging](nix/README.md).

## Meson

Build once from the repository root and stage each package separately.

```sh
meson setup build-release --prefix=/usr --buildtype=release -Dtests=disabled
meson compile -C build-release
meson install -C build-release --no-rebuild --tags pollen-toolkit --destdir "$PWD/build-release/pkg/toolkit"
meson install -C build-release --no-rebuild --tags pollen-settings --destdir "$PWD/build-release/pkg/settings"
meson install -C build-release --no-rebuild --tags pollen-desktop --destdir "$PWD/build-release/pkg/desktop"
```

Use the root `VERSION` for both packages. Settings depends on that exact
version of `pollen-toolkit`. To build just the toolkit, use
`-Dauto_features=disabled -Dtoolkit=true`. A separate Settings build can use
`-Dauto_features=disabled -Dsettings=enabled -Dtoolkit_libdir=/usr/lib/pollen`
with the matching toolkit installed. Both builds use the headers from the
same source release.
