---
section: Install
order: 2
icon: snowflake
label: NixOS
---

# Install on NixOS

Add Pollen’s flake to your system configuration. You need NixOS unstable, which includes the `programs.umbriel` module. Nix builds Pollen on your computer, so the first switch takes a while. Pollen has no release yet, so expect bugs and changes.

## Add the flake

Add the `pollen` input and the `./pollen.nix` module to your `flake.nix`. Replace `my-pc` with your host name:

```nix
{
  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    pollen.url = "github:noctalia-dev/pollen";
    pollen.inputs.nixpkgs.follows = "nixpkgs";
  };

  outputs = { nixpkgs, pollen, ... }: {
    nixosConfigurations.my-pc = nixpkgs.lib.nixosSystem {
      specialArgs = { inherit pollen; };
      modules = [
        ./configuration.nix
        ./pollen.nix
      ];
    };
  };
}
```

## Set up the desktop

Save this as `pollen.nix` next to your `flake.nix`:

```nix
{ pkgs, pollen, ... }:
let
  packages = pollen.packages.${pkgs.stdenv.hostPlatform.system};
in
{
  programs.umbriel = {
    enable = true;
    package = packages.umbriel;
    portalPackage = packages.xdg-desktop-portal-umbriel;
  };

  environment.systemPackages = [
    packages.pollen-session
    packages.pollen-desktop
    packages.pollen-settings
    packages.pollen-greeter # Lock screen
    packages.luciole
    packages.pollen-calc
    pkgs.kitty # Terminal opened by Super + Return
  ];

  services.displayManager.sessionPackages = [ packages.pollen-session ];
  systemd.packages = [ packages.pollen-session ];

  xdg.portal.configPackages = [ packages.pollen-session ];
  xdg.portal.extraPortals = [
    packages.pollen-desktop
    packages.luciole
  ];

  services.pipewire.enable = true;
  services.gvfs.enable = true; # Network folders and phones in Luciole
  services.udisks2.enable = true; # USB drives in Luciole
}
```

If you already import the NixOS module from Umbriel’s own flake, remove it. It turns off the module this page uses.

Keep your login manager. Add `pollen.nix` to Git if your configuration is a repository, because flakes ignore files Git doesn’t know about. Then switch:

```sh
sudo nixos-rebuild switch --flake .#my-pc
```

Next, [log in to Pollen](first-login.md).

## Leave an app out

Remove `packages.pollen-calc` if you don’t want Calculator. To skip Luciole, remove it from both lists. Pollen then uses GTK’s Open and Save dialogs.

## Try one app first

You can run some apps without installing the desktop:

```sh
nix run github:noctalia-dev/pollen#luciole
nix run github:noctalia-dev/pollen#pollen-calc
```

## Update Pollen

```sh
nix flake update pollen
sudo nixos-rebuild switch --flake .#my-pc
```

Your session keeps running during the switch. Sign out and back in to use the new version.

## Use the GnuPG prompt

To enter passphrases in a Pollen window, add this to `pollen.nix`:

```nix
programs.gnupg.agent = {
  enable = true;
  pinentryPackage = packages.pinentry-pollen;
};
```

If you also sign in without a display, use `packages.pinentry-pollen.override { terminalPinentry = pkgs.pinentry-curses; }` as the package.

## Use the Pollen login screen

There is no NixOS module for Pollen’s login manager yet. The lock screen works with the one you have. To package the login manager yourself, see the [Nix packaging notes](https://github.com/noctalia-dev/pollen/blob/main/packaging/nix/README.md#package-the-login-manager).
