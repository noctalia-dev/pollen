# Session

Choose **Pollen** at login or run `pollen-session` from a TTY. Install Pollen Desktop and a matching Umbriel with `start-umbriel-desktop` first. The **Umbriel** entry still starts the compositor on its own.

Once Umbriel is ready, the session starts Desktop and its Polkit authentication agent. It restarts each independently on failure and stops both at logout. If another agent already handles authentication for this session, `pollen-polkit` exits quietly.

With systemd, check `systemctl --user status umbriel@pollen.service pollen-desktop.service pollen-polkit.service`. With dinit, use `dinitctl --user status pollen-desktop pollen-polkit`. The session starts these services automatically. Without a user manager, the launcher supervises both programs directly.

Run `pollen-session --restart-desktop` to restart a running or paused Desktop with your configured plugins. A manual restart resets the failure count.

If Desktop fails three times within a minute, the session pauses automatic restarts and shows a [recovery panel](../docs/recovery.md#restart-desktop). The same limit applies with and without a user manager. The Polkit agent has its own restart limit.

Run `pollen-session --reports` to [review, copy or save a failure report](../docs/recovery.md#review-a-failure-report) without restarting Desktop.

If you previously started `pollen-desktop` from Umbriel's autostart list, remove that entry when switching to the Pollen session. Otherwise both launchers try to start Desktop.

By default, windows stack freely, apps that ask for a title bar get one, Super opens the Pollen launcher, and the volume, media and brightness keys use Pollen. Your own `umbriel/config.toml` or a system configuration takes precedence over those defaults. If you copied the standalone shortcuts, change them in **Settings → Keyboard shortcuts**. Set Super to `pollen-msg panel-toggle launcher`.

Settings saves changes in `$XDG_STATE_HOME/pollen/umbriel.toml`, normally `~/.local/state/pollen/umbriel.toml`. It leaves the base configuration alone. See [Configuration](../docs/reference/umbriel/README.md).
