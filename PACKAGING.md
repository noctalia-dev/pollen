# Packaging

Distribution packages built from this repository. See [ARCHITECTURE.md](ARCHITECTURE.md#packages).
To install Pollen, follow the [installation guides](README.md#install-from-source). This page is for packagers.

For Nix, see [Nix packaging](packaging/nix/README.md).
On Arch Linux, [`packaging/arch/PKGBUILD`](packaging/arch/PKGBUILD) builds the clone it sits in as a single `pollen-git` package.

## Build dependencies

The `depends` and `makedepends` lists in the [PKGBUILD](packaging/arch/PKGBUILD) cover Arch Linux. On Fedora 44:

```sh
sudo dnf install git just meson gcc-c++ dbus-daemon \
  stb_image_resize2-devel stb_image_write-devel json-devel tomlplusplus-devel jemalloc-devel \
  wayland-devel wayland-protocols-devel libglvnd-devel mesa-libgbm-devel libxkbcommon-devel \
  'pkgconfig(wlroots-0.20)' 'pkgconfig(libdisplay-info)' 'pkgconfig(libdrm)' 'pkgconfig(libinput)' \
  'pkgconfig(libei-1.0)' 'pkgconfig(libeis-1.0)' 'pkgconfig(libudev)' 'pkgconfig(pixman-1)' \
  'pkgconfig(xcb-icccm)' 'pkgconfig(xcb-ewmh)' 'pkgconfig(xcursor)' \
  freetype-devel fontconfig-devel cairo-devel pango-devel harfbuzz-devel glib2-devel \
  librsvg2-devel libwebp-devel libjxl-devel lcms2-devel libpng-devel \
  sdbus-cpp-devel polkit-devel pam-devel libxcrypt-devel libassuan-devel libgpg-error-devel \
  pipewire-devel wireplumber-devel libsndfile-devel \
  libcurl-devel libxml2-devel libical-devel libsecret-devel libsodium-devel md4c-devel \
  libqalculate-devel libarchive-devel xz-devel libacl-devel
```

To run Pollen, also install `xdg-desktop-portal-gtk`. Without it, apps can't take screenshots through the portal.

## Meson

Build once from the repository root and stage each package separately.

```sh
meson setup build-release --prefix=/usr --buildtype=release -Dtests=disabled -Dgreeter=enabled
meson compile -C build-release
meson install -C build-release --no-rebuild --tags umbriel --destdir "$PWD/build-release/pkg/umbriel"
meson install -C build-release --no-rebuild --tags xdg-desktop-portal-umbriel --destdir "$PWD/build-release/pkg/portal"
meson install -C build-release --no-rebuild --tags pollen-toolkit --destdir "$PWD/build-release/pkg/toolkit"
meson install -C build-release --no-rebuild --tags pollen-calc --destdir "$PWD/build-release/pkg/calculator"
meson install -C build-release --no-rebuild --tags pinentry-pollen --destdir "$PWD/build-release/pkg/pinentry"
meson install -C build-release --no-rebuild --tags luciole --destdir "$PWD/build-release/pkg/luciole"
meson install -C build-release --no-rebuild --tags pollen-settings --destdir "$PWD/build-release/pkg/settings"
meson install -C build-release --no-rebuild --tags pollen-desktop --destdir "$PWD/build-release/pkg/desktop"
meson install -C build-release --no-rebuild --tags pollen-greeter --destdir "$PWD/build-release/pkg/greeter"
meson install -C build-release --no-rebuild --tags pollen-session --destdir "$PWD/build-release/pkg/session"
```

Use the root `VERSION` for all packages. Umbriel, Calculator, Desktop, Settings, Luciole, Greeter and Pinentry require that
exact version of `pollen-toolkit`. Calculator and Desktop use libqalculate and toml++. Desktop also requires sdbus-c++ 2.0 or newer
and the Polkit agent library (`polkit-agent-1`). Ship `pollen-polkit` alongside
`pollen-desktop` and use the system Polkit authentication helper.
Settings uses libXcursor to preview pointer themes without connecting to an
X server, libpipewire for speaker and microphone tests and libxcrypt
to prepare passwords for AccountsService. Recommend AccountsService at
runtime for local account management.
Include GLib’s `gio` command on the session `PATH` for launching applications
selected in Startup & Session.
On glibc, Desktop and Umbriel link jemalloc when it is found; builds with
`-Dauto_features=disabled` need `-Djemalloc=enabled` to keep it.

Recommend `git` at runtime for `pollen-desktop` to browse, install and update
plugins from Git repositories. Local plugin folders work without Git.

List `ddcutil` as an optional or recommended dependency of `pollen-desktop`.
It controls the brightness of external displays and needs access to
`/dev/i2c-*`, which its own udev rule normally grants.

To build the toolkit separately, use `-Dauto_features=disabled -Dtoolkit=true`.
With the matching toolkit installed, configure each app from the same
source release using `-Dauto_features=disabled -Dtoolkit_libdir=/usr/lib/pollen`
and one of `-Dumbriel=enabled`, `-Dportal=enabled`, `-Dcalculator=enabled`, `-Ddesktop=enabled`, `-Dsettings=enabled`, `-Dluciole=enabled`, `-Dgreeter=enabled` or `-Dpinentry=enabled`.

## Umbriel and its portal

Build Umbriel alone with `-Dauto_features=disabled -Dumbriel=enabled`. Use Meson 1.3 or newer,
wlroots 0.20.1 or later in the 0.20 series with session and libinput support,
Wayland server 1.24 or newer and wayland-protocols 1.47 or newer.
[Umbriel's build file](umbriel/meson.build) lists the other dependencies.
For ICC profiles, pass `-Dumbriel_lcms2=enabled`. To omit X11 support, set
`-Dumbriel_xwayland=disabled`. Keep `-Dumbriel_harness=disabled` in distribution builds.

Require the matching `pollen-toolkit` for the private `umbriel-app-icon` helper in `libexecdir`,
and `xdg-desktop-portal-umbriel` for screen sharing and global shortcuts.
Ship `start-umbriel`, its `start-umbriel-desktop` symlink, `umbriel.desktop`,
configuration and effects together. Use `-Dumbriel_init=systemd`, `dinit`, `all`
(the default) or `none` to select standalone services. Leave them disabled at install time.

Ship `xdg-desktop-portal-umbriel` with its activation files, `umbriel.portal`,
`umbriel-portals.conf`, `umbriel-share-picker`, `umbriel-global-shortcuts-editor`
and the [portal license](portal/LICENSE). The backend and share picker go in
`libexecdir`, the shortcuts editor in `bindir`. Require the matching toolkit,
xdg-desktop-portal and PipeWire. Umbriel depends on this package, so don't depend on Umbriel in return. The backend needs sdbus-c++ 2.0 or newer.
For a standalone backend with a custom chooser, `-Dportal_picker=false` omits
both the share picker and the shortcuts editor and removes the toolkit dependency.
Keep the helpers enabled for the Pollen session.

## Pinentry

For split packages, ship `pinentry-pollen` and its translations together as
an optional GnuPG prompt. Meson builds it
when the libassuan and libgpg-error development files are present. Use
`-Dpinentry=enabled` to require it or `-Dpinentry=disabled` to skip it.

Leave the choice of [GnuPG prompt](docs/session.md#respond-to-gnupg-prompts)
to the user. The default build requires Wayland with layer shell. To support
terminal-only sessions, set `-Dpinentry_terminal=/usr/bin/pinentry-curses`
to the absolute path of a trusted terminal Pinentry and depend on its package.
Pollen chooses the prompt at startup. Cancelling a graphical prompt or losing
the Wayland connection never starts a second prompt.

## Calculator

Ship `pollen-calc` with its translations and `dev.noctalia.Pollen.Calculator.desktop`.
The launcher's private `libpollen-calc.so` belongs to `pollen-desktop`, not
`pollen-calc`. Setting `-Dcalculator=disabled` omits the standalone app but
leaves launcher calculations available. Desktop still needs libqalculate.

## Luciole

Ship the file manager, both session D-Bus services and the file chooser
portal descriptor together in `luciole`. Require GVfs for remote files
and UDisks2 for drive management. Include GLib networking and shared MIME
data. Recommend libheif for HEIF/AVIF, and Bubblewrap with installed
thumbnailers for formats the toolkit does not decode, such as TIFF.

## Session

Build `pollen-session` alone with `-Dauto_features=disabled -Dsession=enabled`.
It needs no toolkit at build time. Require the matching `pollen-desktop`,
Umbriel with `start-umbriel-desktop` and `xdg-desktop-portal-umbriel` at runtime.
Install Desktop in the configured binary directory and its private
`pollen-desktop-recovery` helper in `libexecdir`. Keep Umbriel’s launcher
and `pollen-msg` on the session `PATH`. Keep the systemd and dinit
user services disabled: selecting Pollen starts them.

Install `pollen-portals.conf` under `share/xdg-desktop-portal/`. The
`xdg-desktop-portal` service uses Umbriel for screenshots and screen
sharing. Include the Umbriel share picker and enable PipeWire for
screen sharing. For file dialogs, Pollen prefers Luciole and falls
back to `xdg-desktop-portal-gtk`. Include the portal definition and
D-Bus service of the file picker you ship.

Require `xdg-desktop-portal-gtk` even when you ship Luciole. It shows the
permission dialog for the Screenshot portal, which is unavailable without it,
and handles notifications, links and printing for sandboxed apps.

## Greeter

The default build skips Greeter if Linux-PAM development files are missing.
Use `-Dgreeter=enabled` to require them. Greeter also needs toml++.
Ship `pollen-greeter` and
`pollen-pam-helper` in the same binary directory, neither setuid. The helper
uses `-Dpam_service=login` by default. If you select a dedicated service,
provide its PAM policy for authentication and account checks.

Keep the [appearance helper, system bus activation files and Polkit actions](greeter/README.md#match-desktop-appearance)
in the `pollen-greeter` package even when another service handles login.
Settings uses its existing Xcursor dependency to publish the login pointer.
The greeter needs no cursor theme package for a shared pointer.

Require a matching Umbriel build for locking. The default package omits
the experimental login manager. If you [package a login service](greeter/README.md#package-a-login-service),
install both [PAM policies](greeter/README.md#pam-policies) and create the
[greeter account’s home directory](greeter/README.md#greeter-account) before
the service starts. The [tmpfiles rule](greeter/README.md#package-options)
creates the home only if `greeter_state_dir` points to it.
For [keyring selection](greeter/README.md#unlock-a-keyring-at-login) with a static
PAM policy, install `pam_pollen_keyring.so` from `<libdir>/security` in the system
PAM module directory or use its absolute path in the interactive login policy.
Keep the keyring providers optional.
Leave the active login manager unchanged during installation.

## GPU Screen Recorder compatibility

List `gpu-screen-recorder` as an optional dependency of `pollen-desktop`.
Keep support for both 5.x (process signals) and 6.x (socket IPC). Raise
the minimum to 6.0 only when every distribution on this list offers a
compatible package.

Recheck Arch Linux, CachyOS, Manjaro Stable, Artix Linux, NixOS (stable
and unstable), Alpine Edge, openSUSE Tumbleweed, Solus, Gentoo GURU,
Fedora, Void Linux, GNU Guix, Debian (stable, testing and unstable),
Ubuntu (LTS and interim releases) and Kali Linux. Check Flathub separately
and distinguish third-party builds such as Fedora COPR from distribution
packages.
