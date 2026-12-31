# Nix packaging

All packages use the repository [version](../../VERSION).

## Build and run

From the repository root, `nix build .#pollen-toolkit` builds the library
alone. Build the apps with `nix build .#pollen-settings`,
`nix build .#pollen-calc`, `nix build .#pollen-desktop`, `nix build .#luciole`, `nix build .#pollen-greeter`
or `nix build .#pinentry-pollen`. Each links against the toolkit. Build the login session with
`nix build .#pollen-session`.

Build the compositor with `nix build .#umbriel` and its portal backend with
`nix build .#xdg-desktop-portal-umbriel`. The compositor wrapper puts Xwayland
and the matching toolkit’s `umbriel-app-icon` on `PATH`. The share picker and
shortcut editor link against that same toolkit.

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

## Choose Pollen Pinentry on NixOS

Pollen Pinentry is optional. If you have `programs.gnupg.agent.enable` turned
on, select the prompt with the `pollen` flake input in scope.

```nix
programs.gnupg.agent.pinentryPackage =
  pollen.packages.${pkgs.stdenv.hostPlatform.system}.pinentry-pollen;
```

For terminal-only sessions, use `pinentry-pollen.override { terminalPinentry = pkgs.pinentry-curses; }`
in place of `pinentry-pollen` above. To develop the prompt on its own, run
`nix develop .#pinentry-pollen` and `just test pinentry`.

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

If you already import Umbriel’s NixOS module, keep that import. With the
`pollen` flake input in scope, point both of the module’s package options
at the same Pollen revision and add Pollen to your existing login manager:

```nix
{ pkgs, ... }:
let
  packages = pollen.packages.${pkgs.stdenv.hostPlatform.system};
  session = packages.pollen-session;
in
{
  programs.umbriel = {
    enable = true;
    package = packages.umbriel;
    portalPackage = packages.xdg-desktop-portal-umbriel;
  };
  environment.systemPackages = [
    session
    packages.pollen-desktop
    packages.pollen-greeter
    packages.pollen-settings
  ];
  environment.pathsToLink = [ "/share/wayland-sessions" ];
  services.displayManager.sessionPackages = [ session ];
  systemd.packages = [ session ];
  xdg.portal.configPackages = [ session ];
  xdg.portal.extraPortals = [ packages.pollen-desktop ];
  services.pipewire.enable = true;
}
```

The session package keeps the running compositor alive during a NixOS
switch. Sign out and back in to use the updated compositor and session launcher.

Umbriel’s module registers the Umbriel and GTK portal backends. Pollen Desktop
provides live Qt color updates through the Settings portal.
To use Luciole for Open and Save dialogs, add its package to the
system portal list, even if you installed Luciole in your user profile.
Use the in-tree package and enable GVfs and UDisks2 for remote files and drives:

```nix
xdg.portal.extraPortals = [
  pollen.packages.${pkgs.stdenv.hostPlatform.system}.pollen-desktop
  pollen.packages.${pkgs.stdenv.hostPlatform.system}.luciole
];
services.gvfs.enable = true;
services.udisks2.enable = true;
```

Without Luciole, Pollen uses GTK for file dialogs. This choice is
independent of the default file manager.

Installing `pollen-greeter` makes the lock screen available to Umbriel.
Your login manager stays unchanged. The default derivation omits the native
`pollen-login` manager. To package it, [select an init service](../../greeter/README.md#package-a-login-service)
in the greeter’s Meson flags and provide the greeter account and both PAM
policies. For appearance sharing, register the greeter package with
`services.dbus.packages` and set `security.polkit.enable = true`.

When packaging `pollen-login`, set `-Dgreeter_umbriel` to the absolute path
of the matching Umbriel executable. Set
`systemd.services.pollen-login.restartIfChanged = false;` in your NixOS
configuration to keep the login manager running across switches.
Keep the Wayland session entries in the
system profile so Greeter can [offer the installed sessions](../../greeter/README.md#verify-the-installation).

To supply the optional [greeter configuration](../../greeter/README.md#configure-the-greeter-account)
through NixOS, set `environment.etc."pollen-greeter/config.toml".mode = "0644";`
alongside its `text` or `source`. This installs a regular file. The login
manager rejects symlinks for both the file and its containing directory.
