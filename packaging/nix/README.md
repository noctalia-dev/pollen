# Nix packaging

Both packages use the repository [version](../../VERSION).

## Build and run

From the repository root, `nix build .#pollen-toolkit` builds the library
alone. `nix build .#pollen-settings` builds Settings against that library.
Run the prototype with `nix run .#pollen-settings`.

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
  user services and portal configuration. It needs packages for Umbriel,
  the desktop shell, the session and the portal.
- `services.displayManager.pollen-greeter` would configure greetd to start
  the login screen. It needs the greeter package and the command to
  launch it under Umbriel.
