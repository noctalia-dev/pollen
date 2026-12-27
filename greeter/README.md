# Greeter

Build the login and lock screen with `just component=greeter build` from the repository root. Install the PAM development files first. Use a matching Umbriel build with `session-lock` and `--greeter` support.

## Lock an existing session

Put `pollen-greeter` on Umbriel’s `PATH`. Press **Super + Ctrl + L** or run `umbriel msg session-lock`. Umbriel starts `pollen-greeter --lock` on a private Wayland connection. Do not start it from an autostart entry. The lock screen uses the session owner’s account and can show the desktop wallpaper and colors. Each connected display shows the unlock form. Click another screen to continue the same attempt there. Only the active screen shows password feedback.

The sign-in and unlock cards follow the panel transparency and blur settings. The greeter blurs only the wallpaper underneath the card. The lock surface stays opaque and the wallpaper used during handoff stays sharp.

Install `pollen-pam-helper` next to `pollen-greeter`, without setuid. Unlocking uses the `login` PAM service by default. To use another system policy, pass a service name such as `-Dpam_service=pollen-greeter` at build time, not a file path. Check that the service supports both authentication and account checks for an unprivileged session owner.

## Sign in with greetd

If you already use greetd, you can configure it separately to run the Pollen login screen. For a dedicated, unprivileged `greeter` account, the `[default_session]` section in `/etc/greetd/config.toml` can look like this. Adjust both absolute paths to the installation prefix.

```toml
[default_session]
user = "greeter"
command = "env UMBRIEL_GREETER_OUTPUTS=/var/lib/pollen-login-appearance/outputs.toml /usr/bin/umbriel --greeter /usr/bin/pollen-greeter"
```

greetd starts a separate Umbriel instance that runs only `pollen-greeter --login`. Choose a local account or enter a username, then choose an installed Wayland session. If no sessions are available, install a session entry under a system `wayland-sessions/` directory. greetd handles authentication and starts the chosen session after the login screen closes.

## Test the login manager prototype

Build `pollen-login` explicitly with `ninja -C build-release greeter/pollen-login` or [stage a login service](#package-a-login-service). The normal build and install skip this privileged prototype. Test it in a disposable guest with a dedicated greeter account and a separate recovery console.

The guest needs separate PAM services in `/etc/pam.d/`. The `pollen-login-greeter` service opens the greeter account’s session. The `pollen-login` service authenticates the user, checks the account and opens the selected Wayland session. Reserve `greeter_vt` for the login screen. The desktop uses a second free VT on seat0. Switching away from the prompt cancels the current attempt.

Before taking the VT, the manager checks that both policies are nonempty regular files owned by root with no group or other write access. If either check fails, it logs the path and exits. The supervisor controls retries. These checks cover file metadata only. Test the distribution’s PAM configuration with a real sign-in.

At startup the manager can switch to its reserved VT when both terminals are free and in text mode. It waits while another session owns either terminal. A manual switch while it waits cancels automatic activation. Return to the reserved VT to bring up the login screen.

Use a matching Umbriel build for the greeter and Pollen desktop. The manager sets `UMBRIEL_HANDOFF_SOCKET` for each session. Umbriel displays the public login background while the next session takes over. The greeter account decodes a fresh copy at logout. Other Wayland sessions can run without this protocol and may show the console during transitions.

If the sign-in prompt crashes, the private Umbriel instance keeps the public background on screen and restarts the prompt. A successful sign-in explicitly completes the handoff. Older login managers and greetd still end their private compositor when the prompt exits.

After logout, failed startup or a missing Pollen readiness signal, the manager starts a fresh greeter. Each session clears its own console and hides the text cursor after claiming its VT. If the manager or PAM worker dies and the kernel returns to text mode, the screen can briefly go black before the login wallpaper returns.

Test both directions in the guest. Check that the returned prompt accepts input, that a locked session stays covered during recovery and that text on a separate recovery VT stays intact.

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

Settings also publishes a `pointer` file in the same directory. It contains one static frame each for the arrow, hand and text cursor at the selected size. Settings decodes these frames in the approved user’s session, so themes installed in a home directory work without giving the greeter access to that directory. The service validates dimensions, hotspots and pixel counts before replacing the file. If the file is absent or invalid, Umbriel supplies the pointer. Switching accounts or turning off sharing removes these images.

The same approval covers `outputs.toml` in that directory. This publicly readable file includes connector names, monitor identifiers (including serial numbers when reported) and display settings. Pollen replaces it when the approved account confirms a display change. Switching accounts or turning sharing off removes the previous layout.

`pollen-login` sets `UMBRIEL_GREETER_OUTPUTS` to the shared layout. With greetd, add the variable to the [greeter command](#sign-in-with-greetd) to use the shared layout, omit it for automatic placement or use a separate root-owned layout. Umbriel checks the displays and their modes before starting the login screen. A missing or incompatible layout leaves automatic placement in effect.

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

Provide the matching toolkit, Umbriel, an unprivileged greeter account and [both PAM policies](#test-the-login-manager-prototype) on the target. Installation creates no accounts, installs no PAM policies and starts or enables no services. It leaves existing greetd configuration untouched.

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
| `greeter_user` | `greeter`. The dedicated account that runs the login screen. |
| `greeter_vt` | `1`. Reserve this VT for the login screen. The systemd unit conflicts with its getty. |
| `greeter_umbriel` | `<bindir>/umbriel`. Set the absolute target path if installed elsewhere. |
| `greeter_pam_service`, `greeter_user_pam_service` | `pollen-login-greeter` for starting the greeter and `pollen-login` for signing in. Use distinct lowercase service names. The separate `pam_service` controls screen unlock. |
| `greeter_openrc_run`, `greeter_runit_sv`, `greeter_logger` | `/sbin/openrc-run`, `/usr/bin/sv` and `/usr/bin/logger`. OpenRC and runit use the logger. |
| `greeter_state_dir`, `greeter_group` | Optional private history directory and the account’s primary group. The group defaults to the account name. |
| `greeter_tmpfiles_dir` | With a private history directory, install its creation rule here. Defaults to `<prefix>/lib/tmpfiles.d`. |

Before selecting the service at boot, check that the account and VT match the package. Keep another console available for recovery. Only one display manager should run on the seat, and no getty should use the reserved VT. To switch back, log out, stop and disable `pollen-login`, then restore the previous service.

When testing an upgrade, log out before stopping the service. Update the greeter and toolkit together and verify the configured PAM service names. Start the service, sign in, log out and sign in again. If startup fails, check the supervisor log from the recovery console. Stop the service and restore the previous packages and policies before retrying.

## Choose a default session

Greeter selects the last session accepted for the listed local account. Otherwise it tries the administrator’s default, **Pollen**, **Umbriel**, then the first available session. **Other User** skips login history. You can always choose another session.

To prefer Umbriel on first login, create `/etc/pollen-greeter/config.toml` as root. Use the session filename without `.desktop`, not its display name. The directory and file must be root-owned, readable by the greeter and not writable by group or others.

```toml
[session]
default = "umbriel"
```

By default, Greeter stores the session ID in `.local/state/pollen-greeter/<uid>.session` under the greeter account’s home. Failed and cancelled logins and screen unlocks never change the saved choice.

For accounts without a writable home, packagers can set `-Dgreeter_state_dir=/var/lib/pollen-greeter` and `-Dgreeter_group=greeter`. Provision this directory before starting the manager using the included creation-only tmpfiles rule or an equivalent native package hook. It must belong to the configured account and its primary group with mode `0700`. Greeter writes `<uid>.session` directly there. Existing permissions and ownership stay intact. If storage is unavailable or unsafe, login still works without history.
