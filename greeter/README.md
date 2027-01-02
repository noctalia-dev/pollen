# Pollen Greeter

Pollen Greeter shows the lock screen in Umbriel and can also handle sign-in at boot.

## Installation

Install [Umbriel](../README.md#start-pollen) first. Then install matching versions of `pollen-greeter` and `pollen-toolkit` from your distribution or [build them from source](#build-from-source). On NixOS, follow the [NixOS guide](../docs/install-nixos.md).

- For **screen locking**, keep your current display manager and [test the lock screen](#lock-an-existing-session). No login service is needed.
- For **sign-in at boot**, you also need the experimental `pollen-login` manager and a service for your init system. If your package includes both, [prepare the target system](#prepare-the-target-system). Otherwise, enable them when building from source.

### Arch Linux

The `pollen-git` package includes the lock screen, `pollen-login`, its account and both PAM policies. See [how to switch to the login screen and back](../docs/install-arch.md#use-the-pollen-login-screen).

### Build from source

Install Meson, Ninja, a C++23 compiler, pkg-config, Wayland Scanner, Wayland protocols, the [toolkit dependencies](../toolkit/meson.build) and the development files for Linux-PAM and toml++. From the repository root, configure a fresh build of Greeter and the matching toolkit.

```sh
meson setup build-greeter --prefix=/usr/local --buildtype=release \
  -Dauto_features=disabled -Dgreeter=enabled
```

For **sign-in at boot**, run this extra step before compiling. This example uses systemd. Replace `/usr/bin/umbriel` with the absolute path to your installed compositor. For OpenRC, runit or dinit, change `greeter_init` and `greeter_service_dir` and set any [dependencies for your init system](#package-a-login-service).

```sh
meson setup --reconfigure build-greeter \
  -Dgreeter_init=systemd -Dgreeter_service_dir=/etc/systemd/system \
  -Dgreeter_umbriel=/usr/bin/umbriel
```

Compile and install either configuration.

```sh
meson compile -C build-greeter
sudo meson install -C build-greeter --no-rebuild
```

This installs the programs under `/usr/local/bin` and leaves your display manager unchanged. If you only need the lock screen, [test locking](#lock-an-existing-session) and skip the login setup below.

For a local development build without installing anything, run `just component=greeter build`. This builds the default package without the login manager.

## Prepare the target system

Use a matching Umbriel build with `POLLEN_LOGIN_SOCKET` and login handoff support. To offer **Pollen** in the session selector, install [`pollen-session` and its desktop dependencies](../PACKAGING.md#session) separately.

### Greeter account

Use a [dedicated account](#configure-the-greeter-account) (default `greeter`). Before starting Umbriel, `pollen-login` switches to that account and enters the home directory listed by `getent passwd greeter`. If the directory is missing or inaccessible, the session exits with status 126. Setting `greeter.state_dir` changes only where Greeter remembers session choices.

If you need to create the account, this example uses [useradd](https://man7.org/linux/man-pages/man8/useradd.8.html). Check the path to `nologin` on your distribution first.

```sh
sudo useradd --system --user-group --create-home \
  --home-dir /var/lib/greeter --shell /usr/sbin/nologin greeter
```

### PAM policies

The source install supplies no PAM policies. Use your distribution’s graphical login policies to configure two separate [PAM services](https://man7.org/linux/man-pages/man5/pam.d.5.html) in `/etc/pam.d/`. Each session needs a private `XDG_RUNTIME_DIR` from PAM or the session manager.

| Default PAM service | Purpose |
| --- | --- |
| `pollen-login-greeter` | Check the greeter account and open its session without an interactive prompt. |
| `pollen-login` | Authenticate the user, check the account and open the selected Wayland session. |

Check the account and both policies before switching display managers. These commands use the default names.

```sh
getent passwd greeter
sudo -H -u greeter /bin/sh -c 'cd "$HOME" && pwd'
stat -Lc '%F %U:%G %a %s %n' /etc/pam.d/pollen-login-greeter /etc/pam.d/pollen-login
```

Both policies must be nonempty regular files owned by root with no group or other write access. If either file fails these checks, `pollen-login` logs the path and exits before taking the login terminal. The supervisor controls retries. Keep your current display manager until both policies are in place.

### Unlock a keyring at login

Choose the password store you use. Set `keyring` in the existing `[greeter]` section of [`/etc/pollen-greeter/config.toml`](#configure-the-greeter-account). This example selects KDE Wallet.

```toml
[greeter]
keyring = "kwallet"
```

| Value | What Pollen Login does | Arch package |
| --- | --- | --- |
| `system` (default) | Keep the package’s existing PAM behavior. On Arch this tries GNOME Keyring when installed. | |
| `none` | Skip Pollen’s optional keyring hooks. | |
| `gnome` | Unlock the GNOME login keyring. | `gnome-keyring` |
| `kwallet` | Unlock KDE Wallet. | `kwallet-pam` |
| `oo7` | Unlock the oo7 login keyring. | `oo7` |

This setting applies to all accounts at sign-in. Reboot after changing it. The keyring must use the account password and support password unlock. Signing in with a face or fingerprint alone leaves the password unavailable. Unlocking the screen uses a separate PAM service. A missing provider or a different keyring password can leave the keyring locked while sign-in still succeeds.

On NixOS, use the [Pollen Login module](../docs/install-nixos.md#unlock-a-keyring-at-login). For other packages, check that the interactive login policy supports this setting. On Arch, merge the new `pollen-login.pacnew` if you customized that policy.

For a static PAM policy, see the [Arch example](../packaging/arch/pollen-login.pam). Keep your distribution’s authentication, account and session requirements. Place each `pam_pollen_keyring.so` condition immediately before its optional provider. The selector checks the provider name set by the login manager and skips one rule on a mismatch. The providers handle the password within PAM. If your system already runs a keyring module in an included policy, those rules remain independent of this setting.

### Enable the login screen

Test in a disposable guest first. Reserve one virtual terminal (VT) for the login screen (`greeter_vt`, default `tty1`). Leave a second VT free for the desktop and confirm you can sign in on a separate recovery console.

Note the current display manager’s service name so you can restore it. Log out of the graphical session. From the recovery console, stop and disable the previous display manager and check that no getty uses the reserved VT. Only one display manager should manage `seat0`.

Run only the command for your init system. The paths below match the [service examples](#package-a-login-service).

| Init system | Enable Pollen |
| --- | --- |
| [systemd](https://www.freedesktop.org/software/systemd/man/latest/systemctl.html) | `sudo systemctl enable pollen-login.service` selects Pollen as `display-manager.service` for the next graphical boot. |
| [OpenRC](https://github.com/OpenRC/openrc/blob/master/user-guide.md) | `sudo rc-update add pollen-login default` |
| [runit](https://docs.voidlinux.org/config/services/index.html) | `sudo ln -s /etc/sv/pollen-login /var/service/` starts the service immediately. |
| [dinit](https://davmac.org/projects/dinit/man-pages-html/dinitctl.8.html) | `sudo dinitctl --offline enable pollen-login` |

Reboot if the service hasn’t started yet.

### Verify the installation

[Sign in](#sign-in-with-pollen), [lock and unlock](#lock-an-existing-session), log out, then sign in again. Check both transitions on every display for a black frame or visible console. Verify that a locked session stays covered during prompt recovery and that text on a separate recovery VT stays intact.

If the session list is empty, check the `.desktop` files in `/usr/local/share/wayland-sessions`, `/usr/share/wayland-sessions` or `/run/current-system/sw/share/wayland-sessions`. The directory and entries must be root-owned with no group or other write access. Check that the session command and any `TryExec` program are installed.

If sign-in fails, check the service log from the recovery console. On systemd, run `sudo journalctl -b -u pollen-login.service`. To switch back, stop and disable `pollen-login`, re-enable your previous display manager and reboot.

Log out before stopping the service for an upgrade. Update the greeter and toolkit together and verify the configured PAM service names.

### Display handoff and recovery

At startup the manager can switch to its reserved VT when both terminals are free and in text mode. It waits while another session owns either terminal. A manual switch while it waits cancels automatic activation. Switching away during sign-in cancels the current attempt. Return to the reserved VT to try again.

During sign-in and logout, Umbriel keeps the public login background visible while the next session takes over. At logout the greeter account decodes a fresh copy. The manager sets up the handoff automatically. Other Wayland sessions can start without handoff support and may show the console during transitions.

If the sign-in prompt crashes, Umbriel keeps the background visible and restarts the prompt. When the manager launches `pollen-session`, it waits up to 15 seconds for the compositor to connect before returning to a fresh greeter. A manager or PAM worker crash can briefly leave the screen black before the wallpaper returns.

## Sign in with Pollen

If your account is selected, type your password and press **Enter** or click **Log in**. Follow any additional prompts from your system.

Click your name to change accounts, or select **Other user** to enter a username. The account list shows public profile pictures from AccountsService when available.

Click the session name to choose **Pollen** for the full desktop, **Umbriel** for the compositor alone, or another installed Wayland session. You can [set a default session](#choose-a-default-session) for first sign-in.

Every active display shows the same form at sign-in and unlock. Click the password field on another display to continue there. Only the focused display shows password feedback.

The system service runs `pollen-login` as root. It starts a private Umbriel instance and `pollen-greeter --login` under the dedicated greeter account. Umbriel passes `POLLEN_LOGIN_SOCKET` to the prompt so it can contact the manager directly. The manager sets this variable automatically.

After authentication, the selected session starts under the user’s account on a second VT. Logging out returns to a fresh greeter.

## Lock an existing session

Install `pollen-greeter` and `pollen-pam-helper` together in a directory on Umbriel’s `PATH`, both without setuid. Use matching versions of the Pollen toolkit and Umbriel.

Press **Super + Ctrl + L** or run `umbriel lock`. Umbriel starts `pollen-greeter --lock` on a private Wayland connection. Leave it out of autostart. The lock screen uses the signed-in user’s account and appearance. It works independently of `pollen-login`.

Unlocking uses the `login` PAM service by default. To choose another policy, pass a service name such as `-Dpam_service=pollen-greeter` at build time. The policy must support authentication and account checks for the unprivileged session owner.

After a minute of inactivity or when all displays turn off, the lock screen clears any unfinished answer. If you see only **Unlock** when you return, move the pointer on either display or press **Enter** to reopen the prompt.

## Configure the greeter account

Use `/etc/pollen-greeter/config.toml` for the greeter account, [default session](#choose-a-default-session) and [login appearance](#customize-the-login-screen). The file is optional. Each omitted key in `[greeter]` keeps its package default.

```sh
sudo mkdir -p /etc/pollen-greeter
sudo nano /etc/pollen-greeter/config.toml
```

For example, to run the sign-in screen as the existing unprivileged account `greeter` and store session choices outside its home, add this section.

```toml
[greeter]
user = "greeter"
state_dir = "/var/lib/pollen-greeter"
```

Use a dedicated account with a nonzero UID and primary GID. For `state_dir`, provision a private directory at an absolute path, owned by that account and its primary group with mode `0700`. Greeter never creates this directory, changes its ownership or moves old history. If a separate history directory is unavailable, sign-in still works without history.

Root must own the configuration directory and file. Give the greeter account read access and reserve write access for root. A directory with mode `0755` and a regular file with mode `0644` work. Neither may be a symlink. Check both with

```sh
stat -c '%U:%G %a %n' /etc/pollen-greeter /etc/pollen-greeter/config.toml
```

At startup, `pollen-login` logs an error and exits before taking the VT if the file fails these checks, exceeds 64 KiB, contains invalid TOML or has invalid `[greeter]` options. It also checks that the account exists. Correct the problem from a recovery console. To apply an account change, reboot or log out before restarting the manager. Stopping it ends the session it started.

## Fingerprint and face authentication

Administrators can enable each of these PAM services independently when the scan alone may authorize access. Pollen installs none of them by default.

| Service under `/etc/pam.d/` | When it runs |
| --- | --- |
| `pollen-login-fingerprint` | On account selection in `pollen-login`. For **Other user**, enter the username first. |
| `pollen-login-face` | Once per sign-in attempt, on account selection or the first keyboard or pointer interaction with a preselected account. For **Other user**, enter the username first. |
| `pollen-unlock-fingerprint` | On the lock screen for the signed-in user. |
| `pollen-unlock-face` | Once per unlock attempt, after display wake, resume or the first interaction with the lock screen. |

Use the distribution’s biometric module and account checks. The login service must also support credential and session setup. Unlock helpers run as the signed-in user, so choose a module that supports unprivileged clients. Use root-owned files with no group or other write access. The greeter needs to see these files and the unlock helper needs to read its policy.

Each service is a complete alternative to the interactive policy. The first successful transaction that passes account checks can proceed. Scan services cannot ask for typed answers. Keep mandatory combinations such as fingerprint followed by password in the interactive policy alone.

Keep the camera module out of interactive policies and their includes so it starts only on request. Enable sign-in and unlock separately. For NixOS, see the [Gaze and Howdy examples](../docs/install-nixos.md#sign-in-or-unlock-with-your-face).

For [Gaze](https://gaze.gundulabs.com/main/guide/pam.html#root-services-must-be-known-to-be-local), use `auth [success=done default=die] pam_gaze.so local` in `pollen-login-face`. The login worker runs as root. Never put `local` in a shared stack. Omit it for `pollen-unlock-face`. Leave simultaneous password prompting off.

For [Howdy](https://github.com/boltgolt/howdy) 3, set `workaround = off` under `[core]` in Howdy’s configuration. Pollen runs the password prompt. This example for local accounts uses `pam_localuser.so` to handle credential setup because Howdy returns `PAM_IGNORE` for that step. Keep the final denial so a failed or skipped scan cannot sign in.

```text
# /etc/pam.d/pollen-login-face
auth       requisite    pam_localuser.so
auth       sufficient   pam_howdy.so
auth       required     pam_deny.so
account    include      pollen-login
session    include      pollen-login
```

Use the same account and session includes for Gaze sign-in. For unlock, only the account check is needed after authentication. Use Howdy for unlock only if the unprivileged helper can run it without exposing private face models.

## Customize the login screen

Greeter reads `/etc/pollen-greeter/config.toml` when the login screen starts. All accounts share the same appearance. The sign-in and unlock cards follow the panel transparency and blur settings. Only the wallpaper underneath the card is blurred. The lock surface stays opaque and the handoff wallpaper stays sharp.

Add the following sections to the [greeter configuration](#configure-the-greeter-account).

```toml
[appearance]
theme_mode = "light"
font_family = "DejaVu Sans"
font_size = 12
corner_radius_scale = 1.65
password_style = "random"

[appearance.wallpaper]
path = "/usr/local/share/backgrounds/login.webp"

[appearance.wallpapers.DP-1]
path = "color:#426369"
```

All settings are optional. The defaults are the dark Pollen palette, the system font at 10 points, a corner radius scale of 1, and filled dots for passwords. Choose `light` or `dark` for `theme_mode`, 8–18 points for `font_size` and 0–2 for `corner_radius_scale`. Set `password_style` to `random` for varied symbols or `default` for dots.

### Match desktop appearance

Turn on **Match desktop appearance** in [Settings → Power & Security → Login Screen](../docs/settings.md#match-the-login-screen-to-your-desktop). An administrator approves one account at a time. While that account is active locally, it can update the public login appearance without another prompt. Switching accounts or turning off sharing requires administrator approval.

With matching enabled, **Preferred display** also selects the initial sign-in prompt. If the chosen display is unavailable or the setting is **Automatic**, the first active display gets keyboard focus.

Shared values apply to fields the administrator leaves unset. Setting `theme_mode` selects the built-in palette unless you supply a custom one. Setting `wallpaper.path` overrides all shared wallpapers. Individual administrator connector settings still take precedence. Only system-wide fonts are available before login.

Install the `pollen-greeter` tag including the `pollen-login-appearance` executable in `libexecdir`, its system D-Bus service and policy under `dbus-1/{system-services,system.d}` and the Polkit actions under `polkit-1/actions` in the system data directory. The system bus starts the helper as root on demand. No setuid bit or systemd unit is needed. Polkit must recognize the active local session, for example through logind or elogind. If authorization is unavailable, the shared copy stays unchanged.

The service stores one root-owned, publicly readable copy in `/var/lib/pollen-login-appearance/appearance`. Keep this directory separate from the greeter account’s private session history. The user session decodes each distinct image once, with a maximum edge of 4096 pixels and a combined limit of 128 MiB including metadata. The copy contains the approved account name and UID, appearance values and pixels. Greeter can use it without mounting the user’s home. A failed refresh keeps the last working copy. Turning sharing off removes it.

Settings also publishes a `pointer` file in the same directory. It contains one static frame each for the arrow, hand and text cursor at the selected size. Settings decodes these frames in the approved user’s session, so themes installed in a home directory work without giving the greeter access to that directory. The service validates dimensions, hotspots and pixel counts before replacing the file. If the file is absent or invalid, Umbriel supplies the pointer. Switching accounts or turning off sharing removes these images.

The same approval covers `outputs.toml` in that directory. This publicly readable file includes connector names, monitor identifiers (including serial numbers when reported) and display settings. Pollen replaces it when the approved account confirms a display change. Switching accounts or turning sharing off removes the previous layout.

`pollen-login` passes the shared layout to Umbriel automatically. Umbriel checks the connected displays and their modes before starting the login screen. A missing or incompatible layout leaves automatic placement in effect.

### Wallpapers

Use an absolute image path or a solid color such as `color:#426369`. Images must be regular files owned by root, readable by Greeter and writable only by root. Keep them in a system directory available before sign-in.

Greeter checks the display’s connector name first, then the shared wallpaper. If neither provides a usable path, Greeter looks for `sculpted_drift_dark.webp` or `sculpted_drift_light.webp` to match the mode. Install these optional images under `backgrounds/pollen/2027/` or `wallpapers/pollen/2027/` in a system data directory such as `/usr/share`. Without an image, Greeter uses the palette’s surface color.

### Custom colors

To replace the built-in palette, add all 14 colors in `#RRGGBB` format. This example pairs with the light mode above. Greeter keeps the built-in palette if a color is missing or invalid, or if the main text or primary button label has a contrast ratio below 4.5:1.

```toml
[appearance.palette]
primary = "#674799"
on_primary = "#ffffff"
secondary = "#645970"
on_secondary = "#ffffff"
tertiary = "#795374"
on_tertiary = "#ffffff"
error = "#a92544"
on_error = "#ffffff"
surface = "#faf7ff"
on_surface = "#241f30"
on_surface_variant = "#574e65"
surface_container = "#f0eafa"
outline_variant = "#a092ac"
shadow = "#19151d"
```

## Package a login service

The default build (`-Dgreeter_init=none`) omits `pollen-login` and its init service. To include the manager in the `pollen-greeter` install tag, select one init system or `custom`. For example, a systemd package using an existing account named `greeter` can stage this build.

```sh
meson setup build --prefix=/usr --sysconfdir=/etc \
  -Dauto_features=disabled -Dgreeter=enabled -Dgreeter_init=systemd \
  -Dgreeter_user=greeter -Dgreeter_dependencies=dbus.service
meson compile -C build
meson install -C build --destdir "$PWD/stage" --tags pollen-greeter
```

Installation creates no accounts, installs no PAM policies and starts or enables no services. [Prepare the target system](#prepare-the-target-system) before selecting `pollen-login` as its display manager.

| `greeter_init` | `greeter_service_dir` | Service | Example `greeter_dependencies` |
| --- | --- | --- | --- |
| `systemd` | Defaults to the target’s `systemdsystemunitdir` from `systemd.pc` | `pollen-login.service` | `dbus.service` |
| `openrc` | Set explicitly, e.g. `/etc/init.d` | `pollen-login` | `localmount,dbus,elogind` |
| `runit` | Set explicitly, e.g. `/etc/sv` | `pollen-login/{run,finish,log/run}` | `/var/service/dbus,/var/service/elogind` |
| `dinit` | Set explicitly, e.g. `/etc/dinit.d` | `pollen-login` | `login.target` |
| `custom` | Omit | Package supplies the service | Omit |

Use the target’s actual service names for local mounts, D-Bus and seat management. For runit, supply absolute paths to already enabled services. Provide a private `XDG_RUNTIME_DIR` for each account through PAM or the session manager. With seatd alone the distribution also needs to arrange session accounting and a user bus.

The runit service retries after one second on the first failure. Further failures incur a five-second delay until the manager runs for 30 seconds. Time spent waiting for prerequisites does not count. A clean stop clears the retry history in the service’s `supervise` directory.

### Other supervisors

With `-Dgreeter_init=custom`, provide a service that runs `<bindir>/pollen-login` in the foreground as root with no arguments. Keep the executable root-owned without setuid. The manager takes an exclusive lock in `/run/pollen-login.lock` and needs access to the Linux VTs, `/proc` and `/sys/class/tty/tty0/active`. It manages one local seat, `seat0`.

Route output to the service log, away from the graphical terminal. Send `SIGTERM` to the manager on stop and allow time for session cleanup before forcing termination. Rate-limit restarts after failure. Stopping the manager ends the desktop session it started.

### Package options

| Meson option | Default and purpose |
| --- | --- |
| `greeter_user` | `greeter`. Package default for `greeter.user`. |
| `greeter_vt` | `1`. Reserve this VT for the login screen. The systemd unit conflicts with its getty. |
| `greeter_umbriel` | `<bindir>/umbriel`. Set the absolute target path if installed elsewhere. |
| `greeter_pam_service`, `greeter_user_pam_service` | `pollen-login-greeter` for starting the greeter and `pollen-login` for signing in. Use distinct lowercase service names. The separate `pam_service` controls screen unlock. |
| `greeter_openrc_run`, `greeter_runit_sv`, `greeter_logger` | `/sbin/openrc-run`, `/usr/bin/sv` and `/usr/bin/logger`. OpenRC and runit use the logger. |
| `greeter_state_dir`, `greeter_group` | Optional default for `greeter.state_dir` and the primary group for its tmpfiles rule. The group defaults to the package account name. |
| `greeter_tmpfiles_dir` | With a private history directory, install its creation rule here. Defaults to `<prefix>/lib/tmpfiles.d`. |

To use one directory for the [greeter account](#greeter-account) and its session history, set the account’s home to `/var/lib/greeter` and build with `-Dgreeter_state_dir=/var/lib/greeter`. Apply the tmpfiles rule after creating the account and before starting `pollen-login`. It creates the directory with mode `0700` and leaves existing permissions and ownership unchanged.

To keep history outside the home, for example when the home is read-only, build with `-Dgreeter_state_dir=/var/lib/pollen-greeter` and create the home separately. The tmpfiles rule uses the build-time path, account and group. If you override `state_dir` in `/etc/pollen-greeter/config.toml`, provision that directory separately.

## Choose a default session

Greeter selects the last session accepted for the listed local account. Otherwise it tries the administrator’s default, **Pollen**, **Umbriel**, then the first available session. **Other user** skips login history. You can always choose another session.

To prefer Umbriel on first login, add this section to [`/etc/pollen-greeter/config.toml`](#configure-the-greeter-account). Use the session filename without `.desktop`.

```toml
[session]
default = "umbriel"
```

By default, Greeter stores the session ID in `.local/state/pollen-greeter/<uid>.session` under the greeter account’s home. Failed and cancelled logins and screen unlocks never change the saved choice.

With a [private history directory](#configure-the-greeter-account), Greeter writes `<uid>.session` directly there. See [package options](#package-options) for the tmpfiles rule.
