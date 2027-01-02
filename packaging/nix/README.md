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

The flake’s `pollen-greeter` includes the lock screen, `pollen-login`, its
systemd unit and a tmpfiles rule. The manager uses the flake’s Umbriel
executable. Installing the package alone leaves your login manager unchanged.
For a lock-only build, use `pollen-greeter.override { umbriel = null; }`.

The [Pollen Login module](../../docs/install-nixos.md#use-the-pollen-login-screen)
sets up the `pollen-greeter` system account, its private home at
`/var/lib/pollen-greeter`, both [PAM policies](../../greeter/README.md#pam-policies)
and the systemd service on tty1. It also registers the appearance service
with D-Bus and enables Polkit. A rebuild leaves the running login manager
alone until the next boot.

Register desktops with `services.displayManager.sessionPackages`.
Pollen Login uses `services.displayManager.defaultSession` when an account
has no saved choice. To customize the [login screen](../../greeter/README.md#customize-the-login-screen),
set options under `services.displayManager.pollen-login.settings`.

```nix
services.displayManager.pollen-login.settings.appearance.theme_mode = "light";
```

The module writes these settings to a regular, root-owned
`/etc/pollen-greeter/config.toml`. If you override the greeter account or
history directory, provision them separately. A custom
`services.displayManager.pollen-login.package` needs the login manager and
its systemd unit.
