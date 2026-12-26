# Greeter

Build the login and lock screen with `just component=greeter build` from the repository root. Install the PAM development files first. Use a matching Umbriel build with `session-lock` and `--greeter` support.

## Lock an existing session

Put `pollen-greeter` on Umbriel’s `PATH`. Press **Super + Ctrl + L** or run `pollen-msg session-lock` with Desktop running. Umbriel starts `pollen-greeter --lock` on a private Wayland connection. Do not start it from an autostart entry. The lock screen uses the session owner’s account and can show the desktop wallpaper and colors.

Install `pollen-pam-helper` next to `pollen-greeter`, without setuid. Unlocking uses the `login` PAM service by default. To use another system policy, pass a service name such as `-Dpam_service=pollen-greeter` at build time, not a file path. Check that the service supports both authentication and account checks for an unprivileged session owner.

## Sign in with greetd

For a dedicated, unprivileged `greeter` account, the `[default_session]` section in `/etc/greetd/config.toml` can look like this. Adjust both absolute paths to the installation prefix.

```toml
[default_session]
user = "greeter"
command = "/usr/bin/umbriel --greeter /usr/bin/pollen-greeter"
```

greetd starts a separate Umbriel instance that runs only `pollen-greeter --login`. This screen uses system defaults, not the selected user’s preferences. Choose a local account or enter a username, then choose an installed Wayland session. If no sessions are available, install a session entry under a system `wayland-sessions/` directory. greetd handles authentication and starts the chosen session after the login screen closes.
