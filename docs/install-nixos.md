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

## Unlock a keyring at login

Set `services.displayManager.pollen-login.keyring` to the password store you use. For example, to use oo7, enable its daemon and select its login module.

```nix
services.oo7.enable = true;
services.displayManager.pollen-login.keyring = "oo7";
```

For GNOME Keyring, use `"gnome"` with `services.gnome.gnome-keyring.enable = true;`. For KDE Wallet, use `"kwallet"`. The Pollen Login module includes the KDE Wallet PAM helper with that choice.

The default, `"system"`, keeps your current PAM settings. Unless overridden, Pollen Login follows the console login’s GNOME Keyring setting. Choose `"none"` to disable Pollen Login’s keyring hooks. Rebuild and reboot to apply the change. To unlock automatically, sign in with the same password you use for the keyring.

## Sign in or unlock with your face

Face sign-in and face unlock are independent. Each allows a face match alone to authorize access. Keep password sign-in available. If your system requires both a face match and a password, keep that requirement in the interactive PAM policy and skip these examples.

For fingerprint sign-in and unlock, see the [separate PAM services](https://github.com/noctalia-dev/pollen/blob/main/greeter/README.md#fingerprint-and-face-authentication).

### Gaze

After [setting up Gaze](https://gaze.gundulabs.com/main/guide/nixos.html) and enrolling your face, add either or both examples to `pollen.nix`.

For **Pollen Login**, move any Gaze rule you added to `pollen-login` into the separate service below. Leave password authentication enabled in `pollen-login`. This lets you submit a password while the camera scans. The [`local` argument](https://gaze.gundulabs.com/main/guide/pam.html#root-services-must-be-known-to-be-local) belongs only on the dedicated local login service.

```nix
security.pam.services.pollen-login-face = {
  startSession = true;
  gaze.enable = true;
  rules.auth.gaze.args = [ "local" ];
  unixAuth = false;
  fprintAuth = false;
};
```

For the **lock screen**, use this with any display manager.

```nix
security.pam.services.pollen-unlock-face = {
  gaze.enable = true;
  unixAuth = false;
  fprintAuth = false;
};
```

### Howdy

For local accounts with [Howdy](https://github.com/boltgolt/howdy) 3 already configured and enrolled, add `config` to the arguments at the top of `pollen.nix`, alongside `pkgs` and `pollen`. For **Pollen Login**, use this instead of the Gaze sign-in example.

```nix
services.howdy.settings.core.workaround = "off";
security.pam.services.pollen-login.howdy.enable = false;
security.pam.services.pollen-login-face.text = ''
  auth requisite ${config.security.pam.package}/lib/security/pam_localuser.so
  auth sufficient ${config.services.howdy.package}/lib/security/pam_howdy.so
  auth required ${config.security.pam.package}/lib/security/pam_deny.so
  account include pollen-login
  session include pollen-login
'';
```

Howdy’s `workaround` setting applies system-wide. Pollen handles password entry separately. The local account check also supplies the credential step that Howdy skips.

For the **lock screen**, check whether Howdy also runs in `security.pam.services.login`. Pollen uses that service for interactive unlock by default, and it also affects console logins. Use `pollen-unlock-face` for a separate scan only if Howdy works as the signed-in user. Keep face models private and use Gaze for unlock if Howdy needs root access.
