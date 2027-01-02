---
section: Install
order: 1
icon: package
label: Arch Linux
---

# Install on Arch Linux

The `pollen-git` package builds the latest development version with every Pollen app. It also works on distributions based on Arch. Pollen has no release yet, so expect bugs and changes.

## Install the package

Install `pollen-git` from the [AUR](https://aur.archlinux.org/packages/pollen-git) with your AUR helper, or build it yourself:

```sh
sudo pacman -S --needed base-devel git
git clone https://aur.archlinux.org/pollen-git.git
cd pollen-git
makepkg -si
```

It replaces the separate `umbriel`, `luciole` and `xdg-desktop-portal-umbriel` packages. The **Umbriel** session stays available at login.

**Super + Return** opens Kitty. If you don’t have it, run `sudo pacman -S kitty` or [choose another terminal](shortcuts.md#change-a-desktop-shortcut) for that shortcut.

If you ran `just install` from a Pollen checkout before, first run `sudo ninja -C build-release uninstall` there. Programs left in `/usr/local` would run instead of the packaged ones.

Next, [log in to Pollen](first-login.md).

## Update Pollen

Run these commands in the `pollen-git` folder, then sign out and back in:

```sh
git pull
makepkg -si
```

## Use the Pollen login screen

The package includes Pollen’s login screen, but keeps your current login manager until you switch. Pollen’s login manager is still experimental, so keep your current one installed.

```sh
sudo systemctl disable display-manager.service
sudo systemctl enable pollen-login.service
sudo reboot
```

To [unlock a keyring at login](https://github.com/noctalia-dev/pollen/blob/main/greeter/README.md#unlock-a-keyring-at-login), install the provider you use and select it in `/etc/pollen-greeter/config.toml`.

To switch back, press **Ctrl + Alt + F3** and log in. Disable `pollen-login.service`, enable your previous login manager, such as `sddm.service`, and reboot.

## Use the GnuPG prompt

Installing Pollen leaves your GnuPG configuration alone. To enter passphrases in a Pollen window, [choose its prompt](session.md#respond-to-gnupg-prompts).
