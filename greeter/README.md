# Greeter

Build the login and lock screen with `just component=greeter build` from the repository root. Install the PAM development files first. Use a matching Umbriel build with `session-lock` and `--greeter` support.

## Lock an existing session

Put `pollen-greeter` on Umbriel’s `PATH`. Press **Super + Ctrl + L** or run `umbriel msg session-lock`. Umbriel starts `pollen-greeter --lock` on a private Wayland connection. Do not start it from an autostart entry. The lock screen uses the session owner’s account and can show the desktop wallpaper and colors.

Install `pollen-pam-helper` next to `pollen-greeter`, without setuid. Unlocking uses the `login` PAM service by default. To use another system policy, pass a service name such as `-Dpam_service=pollen-greeter` at build time, not a file path. Check that the service supports both authentication and account checks for an unprivileged session owner.

## Sign in with greetd

For a dedicated, unprivileged `greeter` account, the `[default_session]` section in `/etc/greetd/config.toml` can look like this. Adjust both absolute paths to the installation prefix.

```toml
[default_session]
user = "greeter"
command = "env UMBRIEL_GREETER_OUTPUTS=/var/lib/pollen-login-appearance/outputs.toml /usr/bin/umbriel --greeter /usr/bin/pollen-greeter"
```

greetd starts a separate Umbriel instance that runs only `pollen-greeter --login`. Choose a local account or enter a username, then choose an installed Wayland session. If no sessions are available, install a session entry under a system `wayland-sessions/` directory. greetd handles authentication and starts the chosen session after the login screen closes.

## Test the login manager prototype

Build `pollen-login` explicitly with `ninja -C build-release greeter/pollen-login`. The normal build and install skip this privileged prototype. Test it only in a disposable guest with a dedicated greeter account and an active VT free of other login services.

The guest needs separate PAM services in `/etc/pam.d/`. The `pollen-login-greeter` service opens the greeter account’s session. The `pollen-login` service authenticates the user, checks the account and opens the selected Wayland session. Reserve `greeter_vt` for the login screen. The desktop uses a second free VT on seat0. Switching away from the prompt cancels the current attempt.

Use a matching Umbriel build for the greeter and Pollen desktop. The manager sets `UMBRIEL_HANDOFF_SOCKET` for each session. Umbriel displays the public login background while the next session takes over. The greeter account decodes a fresh copy at logout. Other Wayland sessions can run without this protocol and may show the console during transitions.

After logout, failed startup or a missing Pollen readiness signal, the manager starts a fresh greeter. A crash or timeout can interrupt the picture. Check both directions in the guest and verify that the returned prompt accepts input.

The manager sets `POLLEN_LOGIN_SOCKET` for the greeter and passes the same path as `GREETD_SOCK` for Umbriel’s startup check. The prototype uses its own protocol and runs without a greetd daemon.

## Fingerprint authentication

If a fingerprint may replace a password, administrators can install either of these independent PAM services. Pollen installs neither by default.

| Service under `/etc/pam.d/` | When it runs |
| --- | --- |
| `pollen-login-fingerprint` | On account selection in the native login prototype. For **Other user**, enter the username first. |
| `pollen-unlock-fingerprint` | On the lock screen for the signed-in user. |

Use the distribution’s fingerprint module and account checks. The login service must also support credential and session setup. The unlock service runs without elevated privileges. Use root-owned files with no group or other write access. The greeter needs to see these files and the unlock helper needs to read its policy.

Each service is a complete alternative to the interactive policy. The first successful transaction that passes account checks can proceed. The scan service cannot ask for typed answers. Keep mandatory combinations such as fingerprint followed by password in the interactive policy alone. Check which modules start automatically before enabling a camera or a second reader in that policy.

## Customize the login screen

Greeter reads `/etc/pollen-greeter/config.toml` when the login screen starts. All accounts share the same appearance. The lock screen continues to use the signed-in user’s desktop settings.

Create the directory and file as root. Give the greeter account read access and reserve write access for root. You can combine the following sections with the [default session](#choose-a-default-session) in the same file.

```toml
[appearance]
theme_mode = "light"
font_family = "DejaVu Sans"
font_size = 16
corner_radius_scale = 1.65
time_format = "%I:%M %p"
date_format = "%A, %B %e"
password_style = "random"

[appearance.wallpaper]
path = "/usr/local/share/backgrounds/login.webp"

[appearance.wallpapers.DP-1]
path = "color:#426369"
```

All settings are optional. The defaults are the dark Pollen palette, the system font at 14 logical pixels, a corner radius scale of 1, a 24-hour clock (`%H:%M`), the local weekday and date (`%A, %x`) and filled dots for passwords. Choose `light` or `dark` for `theme_mode`, 10–24 for `font_size` and 0–2 for `corner_radius_scale`. The clock and date use `strftime` formats. Set `password_style` to `random` for varied symbols or `default` for dots.

### Match desktop appearance

The [Login Screen setting](../docs/settings.md#match-the-login-screen-to-your-desktop) supplies values for fields the administrator leaves unset. Setting `theme_mode` selects the built-in palette unless you supply a custom one. Setting `wallpaper.path` overrides all shared wallpapers. Individual administrator connector settings still take precedence. Only system-wide fonts are available before login.

Install the `pollen-greeter` tag including the `pollen-login-appearance` executable in `libexecdir`, its system D-Bus service and policy under `dbus-1/{system-services,system.d}` and the Polkit actions under `polkit-1/actions` in the system data directory. The system bus starts the helper as root on demand. No setuid bit or systemd unit is needed. Polkit must recognize the active local session, for example through logind or elogind. If authorization is unavailable, the shared copy stays unchanged.

The service stores one root-owned, publicly readable copy in `/var/lib/pollen-login-appearance/appearance`. Keep this directory separate from the greeter account’s private session history. The user session decodes each distinct image once, with a maximum edge of 4096 pixels and a combined limit of 128 MiB including metadata. The copy contains the approved account name and UID, appearance values and pixels. Greeter can use it without mounting the user’s home. A failed refresh keeps the last working copy. Turning sharing off removes it.

The same approval covers `outputs.toml` in that directory. This publicly readable file includes connector names, monitor identifiers (including serial numbers when reported) and display settings. Pollen replaces it when the approved account confirms a display change. Switching accounts or turning sharing off removes the previous layout.

New Pollen greetd configurations set `UMBRIEL_GREETER_OUTPUTS` as shown above. For an existing installation, add the variable to the greeter command to use the shared layout with a version of Umbriel that supports it. Omit it for automatic placement, or use a separate root-owned layout to enforce an administrator’s choice. Umbriel checks the displays and their modes before starting the login screen. A missing or incompatible layout leaves automatic placement in effect.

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

The default build (`-Dgreeter_init=none`) leaves greetd configuration and services to the distribution. To ship a login service with `pollen-greeter`, select one init system at build time. For example, a systemd package using an existing account named `greeter` can stage the following build.

```sh
meson setup build --prefix=/usr --sysconfdir=/etc \
  -Dauto_features=disabled -Dgreeter=enabled -Dgreeter_init=systemd \
  -Dgreeter_user=greeter -Dgreeter_dependencies=dbus.service
meson compile -C build
meson install -C build --destdir "$PWD/stage" --tags pollen-greeter
```

Provide the matching toolkit, Umbriel, greetd, its PAM policies and the existing unprivileged account on the target. Installation creates no accounts and starts or enables no services. Build and install use Python 3. The installed service runs greetd directly.

| `greeter_init` | `greeter_service_dir` | Service | Example `greeter_dependencies` |
| --- | --- | --- | --- |
| `systemd` | Defaults to the target’s `systemdsystemunitdir` from `systemd.pc` | `pollen-greeter.service` | `dbus.service` |
| `openrc` | Set explicitly, e.g. `/etc/init.d` | `pollen-greeter` | `localmount,dbus,elogind` |
| `runit` | Set explicitly, e.g. `/etc/sv` | `pollen-greeter/{run,finish,log/run}` | `/var/service/dbus,/var/service/elogind` |
| `dinit` | Set explicitly, e.g. `/etc/dinit.d` | `pollen-greeter` | `login.target` |
| `custom` | Omit | Package supplies the service | Omit |

Use the target’s actual service names for D-Bus, the seat and session runtime. For runit, supply absolute paths to already enabled services. With `custom`, start greetd with `--config` and the generated configuration path.

### Package options

| Meson option | Default and purpose |
| --- | --- |
| `greeter_config` | `<sysconfdir>/greetd/pollen-greeter.toml`. Meson installs it only when missing. Mark it as a preserved configuration file in the package. |
| `greeter_user` | `greeter`. The existing account for `default_session.user`. |
| `greeter_vt` | `1`. Reserve this VT for greetd. The systemd unit conflicts with its getty. |
| `greeter_greetd`, `greeter_umbriel` | `/usr/bin/greetd` and `<bindir>/umbriel`. Set absolute target paths if installed elsewhere. |
| `greeter_pam_service`, `greeter_user_pam_service` | `greetd-greeter` for starting the greeter and `greetd` for signing in. The separate `pam_service` controls screen unlock. |
| `greeter_openrc_run`, `greeter_runit_sv`, `greeter_logger` | `/sbin/openrc-run`, `/usr/bin/sv` and `/usr/bin/logger`. OpenRC and runit use the logger. |
| `greeter_state_dir`, `greeter_group` | Optional private history directory and the account’s primary group. The group defaults to the account name. |
| `greeter_tmpfiles_dir` | With a private history directory, install its creation rule here. Defaults to `<prefix>/lib/tmpfiles.d`. |

Keep the dedicated configuration root-controlled. The stock `/etc/greetd/config.toml` stays untouched. Before selecting the service at boot, check that the configured account and VT match the package and that no other display manager or getty will use that VT.

## Choose a default session

Greeter selects the last session greetd accepted for the listed local account. Otherwise it tries the administrator’s default, **Pollen**, **Umbriel**, then the first available session. **Other User** skips login history. You can always choose another session.

To prefer Umbriel on first login, create `/etc/pollen-greeter/config.toml` as root. Use the session filename without `.desktop`, not its display name. The directory and file must be root-owned, readable by the greeter and not writable by group or others.

```toml
[session]
default = "umbriel"
```

By default, Greeter stores the session ID in `.local/state/pollen-greeter/<uid>.session` under the greeter account’s home. Failed and cancelled logins and screen unlocks never change the saved choice.

For accounts without a writable home, packagers can set `-Dgreeter_state_dir=/var/lib/pollen-greeter` and `-Dgreeter_group=greeter`. Provision this directory before starting greetd using the included creation-only tmpfiles rule or an equivalent native package hook. It must belong to the configured account and its primary group with mode `0700`. Greeter writes `<uid>.session` directly there. Existing permissions and ownership stay intact. If storage is unavailable or unsafe, login still works without history.
