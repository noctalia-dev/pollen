# Nix packaging

All packages use the repository [version](../../VERSION). To install Pollen on NixOS, follow the [NixOS guide](../../docs/install-nixos.md).

## Build and run

From the repository root, `nix build .#pollen-toolkit` builds the library
alone. Build the apps with `nix build .#pollen-settings`,
`nix build .#pollen-calc`, `nix build .#pollen-desktop`, `nix build .#luciole`, `nix build .#pollen-greeter`
or `nix build .#pinentry-pollen`. Each links against the toolkit. Build the login session with
`nix build .#pollen-session`.

Build the compositor with `nix build .#umbriel` and its portal backend with
`nix build .#xdg-desktop-portal-umbriel`. The compositor wrapper puts Xwayland
on `PATH`. Its icon helper, the share picker and the shortcut editor link
against the matching toolkit.

Both components are in the default `nix develop` shell. For a component-only
build, use `nix develop .#umbriel` or `nix develop .#xdg-desktop-portal-umbriel`,
then `just build` and `just test umbriel` or `just test portal`, respectively.

A local flake only includes files Git knows about. Add new source files
from the repository root so you include changes in sibling components.

Run Settings with `nix run .#pollen-settings` or Desktop with
`nix run .#pollen-desktop`. For [local development](../../desktop/README.md#running-locally),
use `just run` in the component directory for incremental builds. The
desktop-only shell uses `build-desktop-debug/` and the full shell uses
`build-debug/`. Release builds have their own directories too.

Run Calculator with `nix run .#pollen-calc`. For a Calculator-only build,
use `nix develop .#pollen-calc` and `just run calculator`.

Run the file manager with `nix run .#luciole`. For a Luciole-only build,
use `nix develop .#luciole` and `just run luciole`.

Use `nix develop .#pollen-greeter` and `just build` for a Greeter-only
build. Umbriel launches Greeter over a private connection, so it cannot
run directly with `nix run`.

To develop the GnuPG prompt on its own, run `nix develop .#pinentry-pollen`
and `just test pinentry`.

## Use the packages without flakes

Use the same recipes from a local checkout. This example installs Settings.
Adjust the path to the checkout relative to your NixOS configuration.

```nix
{ pkgs, ... }:
let
  pollen = ./pollen/packaging/nix;
  pollen-toolkit = pkgs.callPackage (pollen + "/pollen-toolkit.nix") { };
  pollen-settings = pkgs.callPackage (pollen + "/pollen-settings.nix") { inherit pollen-toolkit; };
in
{
  environment.systemPackages = [ pollen-settings ];
}
```

## Package the login manager

Installing `pollen-greeter` makes the lock screen available to Umbriel and
leaves your login manager unchanged. The default derivation omits the native
`pollen-login` manager. To package it, [select an init service](../../greeter/README.md#package-a-login-service)
in the greeter’s Meson flags and provide the greeter account and both PAM
policies. For appearance sharing, register the greeter package with
`services.dbus.packages` and set `security.polkit.enable = true`.

When packaging `pollen-login`, set `-Dgreeter_umbriel` to the absolute path
of the matching Umbriel executable. Set
`systemd.services.pollen-login.restartIfChanged = false;` in your NixOS
configuration to keep the login manager running across switches.
Set `environment.pathsToLink = [ "/share/wayland-sessions" ];` to keep the
session entries in the system profile, so Greeter can
[offer the installed sessions](../../greeter/README.md#verify-the-installation).

To supply the optional [greeter configuration](../../greeter/README.md#configure-the-greeter-account)
through NixOS, set `environment.etc."pollen-greeter/config.toml".mode = "0644";`
alongside its `text` or `source`. This installs a regular file. The login
manager rejects symlinks for both the file and its containing directory.
