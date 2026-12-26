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
command = "/usr/bin/umbriel --greeter /usr/bin/pollen-greeter"
```

greetd starts a separate Umbriel instance that runs only `pollen-greeter --login`. Choose a local account or enter a username, then choose an installed Wayland session. If no sessions are available, install a session entry under a system `wayland-sessions/` directory. greetd handles authentication and starts the chosen session after the login screen closes.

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
