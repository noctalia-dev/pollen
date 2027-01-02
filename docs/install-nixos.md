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

## Configure your account

To turn off desktop sounds for one user, add this to `pollen.nix`. Replace `alex` with your username.

::: tabs
== Home Manager
```nix
home-manager.users.alex = {
  imports = [ pollen.homeModules.default ];
  programs.pollen = {
    enable = true;
    package = null; # NixOS already installs Desktop
    settings.audio.enable_sounds = false;
  };
};
```
== Hjem
```nix
hjem.users.alex = {
  imports = [ pollen.hjemModules.default ];
  programs.pollen = {
    enable = true;
    package = null; # NixOS already installs Desktop
    settings.audio.enable_sounds = false;
  };
};
```
:::

Remove the `package` line to install Desktop for just this user. Set [Desktop preferences](reference/pollen/README.md) with Nix attributes, TOML text or `settings = ./desktop.toml;`. Changes in Settings take priority until you reset them.

The same import lets you configure [`programs.umbriel`](reference/umbriel/README.md) and [`programs.luciole`](reference/luciole/README.md) independently. If you already manage either elsewhere, replace `.default` with `.pollen` to import just Desktop. Single imports also exist for `.umbriel` and `.luciole`.

## Use Tack

If you manage your inputs with [Tack](https://github.com/manic-systems/tack), add Pollen to your existing pins.

```sh
tack add pollen github:noctalia-dev/pollen --flake
```

In your `nixosSystem` configuration, use `specialArgs.pollen = (import ./.tack).pollen;` to make the same packages and modules available in `pollen.nix`. Run `tack update pollen` to update the pin.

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

In a terminal-only session, the flake’s Pinentry uses `pinentry-curses` automatically. To require Wayland, use `packages.pinentry-pollen.override { terminalPinentry = null; }`.

## Use the Pollen login screen

The desktop setup above keeps your current login screen. To use Pollen Login instead, disable your current display manager and add these lines inside the configuration in `pollen.nix`.

```nix
imports = [ pollen.nixosModules.pollen-login ];
services.displayManager.pollen-login.enable = true;
```

The module starts Pollen Login at boot and lists your installed Wayland sessions. Keep the desktop setup above if you want to sign in to Pollen. You can also use the login screen with another Wayland desktop.

To keep your current session running while changing display managers, build the next boot configuration and reboot when ready.

```sh
sudo nixos-rebuild boot --flake .#my-pc
```

If you can’t sign in, select your previous generation in the boot menu.

## Unlock with your face

If you’ve already [set up Gaze on NixOS](https://gaze.gundulabs.com/main/guide/nixos.html) and enrolled your face, add this to `pollen.nix` to allow a face match instead of a password on the lock screen.

```nix
security.pam.services.pollen-unlock-face = {
  gaze.enable = true;
  unixAuth = false;
  fprintAuth = false;
};
```

The camera starts when the display wakes, the computer resumes or you interact with the lock screen. You can still type your password. This works with any login manager and leaves sign-in at boot unchanged.

For fingerprint sign-in and unlock, see the [separate PAM services](https://github.com/noctalia-dev/pollen/blob/main/greeter/README.md#fingerprint-and-face-authentication).
