# Nix packaging

All packages use the repository [version](../../VERSION).

## Build and run

From the repository root, `nix build .#pollen-toolkit` builds the library
alone. Build the apps with `nix build .#pollen-settings` or
`nix build .#pollen-desktop`. Both link against the toolkit.

A local flake only includes files Git knows about. Add new source files
from the repository root so you include changes in sibling components.

Run Settings with `nix run .#pollen-settings` or Desktop with
`nix run .#pollen-desktop`. For [local development](../../desktop/README.md#running-locally),
use `just run` in the component directory for incremental builds. The
desktop-only shell uses `build-desktop-debug/` and the full shell uses
`build-debug/`. Release builds have their own directories too.

## Install Settings on NixOS

With a flake input named `pollen` in scope, select the package for your host.

```nix
environment.systemPackages = [
  pollen.packages.${pkgs.stdenv.hostPlatform.system}.pollen-settings
];
```

Without flakes, use the same recipes from a local checkout. Adjust the path
to the checkout relative to your NixOS configuration.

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

Installing Settings leaves your desktop session and login manager unchanged.

## NixOS integration

Two NixOS modules are still pending. Keeping them separate lets users
start Pollen from another login manager.

- `services.desktopManager.pollen` would register the Wayland session,
  user services and portal configuration. It still needs packages for
  Umbriel, the session and the portal.
- `services.displayManager.pollen-greeter` would configure greetd to start
  the login screen. It needs the greeter package and the command to
  launch it under Umbriel.
