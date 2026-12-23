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

Use the root `VERSION` for all packages. Desktop and Settings require that
exact version of `pollen-toolkit`. Desktop also requires sdbus-c++ 2.0 or newer.
Settings uses libxcrypt to prepare passwords for AccountsService. Recommend
AccountsService at runtime for local account management.
Include GLib’s `gio` command on the session `PATH` for launching applications
selected in Startup & Session.
On glibc, Desktop links jemalloc when it is found; builds with
`-Dauto_features=disabled` need `-Djemalloc=enabled` to keep it.

List `ddcutil` as an optional or recommended dependency of `pollen-desktop`.
It controls the brightness of external displays and needs access to
`/dev/i2c-*`, which its own udev rule normally grants.

To build the toolkit separately, use `-Dauto_features=disabled -Dtoolkit=true`.
With the matching toolkit installed, configure each app from the same
source release using `-Dauto_features=disabled -Dtoolkit_libdir=/usr/lib/pollen`
and either `-Ddesktop=enabled` or `-Dsettings=enabled`.
