---
section: Install
order: 3
icon: terminal
label: Other distributions
---

# Build from source

On a distribution without a Pollen package, build and install it yourself. Pollen has no release yet, so expect bugs and changes.

## Build and install

1. Install the [build dependencies](https://github.com/noctalia-dev/pollen/blob/main/PACKAGING.md#build-dependencies). The list has a ready-made command for Fedora.
2. Get the source, then build and install it under `/usr/local`:

```sh
git clone https://github.com/noctalia-dev/pollen.git
cd pollen
just install
```

Remove any separate `umbriel`, `luciole` or `xdg-desktop-portal-umbriel` packages, so you don’t mix two versions of the same program.

Next, [log in to Pollen](first-login.md).

## Leave an app out

To skip Calculator, the GnuPG prompt or both, set the options before you install:

```sh
just configure release -Dcalculator=disabled -Dpinentry=disabled
just install
```

Your choices stay in place for later builds. To go back, run `just configure release -Dcalculator=auto -Dpinentry=auto`.

## Update Pollen

```sh
git pull
just install
```

Sign out and back in to use the new version.

## Remove Pollen

```sh
sudo ninja -C build-release uninstall
```

## Use the Pollen login screen

The build includes the lock screen if the PAM development files are installed. Your login manager stays as it is. To use Pollen’s experimental login screen at boot, follow the [greeter guide](https://github.com/noctalia-dev/pollen/blob/main/greeter/README.md#installation).
