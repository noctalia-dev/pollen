---
section: Umbriel
config: portal
order: 14
icon: monitor
label: Sharing portal
---

# Sharing and app permissions

Apps use Umbriel’s desktop portal to request a screen share, screenshot or color sample. Set the picker and capture commands in `$XDG_CONFIG_HOME/xdg-desktop-portal-umbriel/config.toml`, normally `~/.config/xdg-desktop-portal-umbriel/config.toml`. For Pollen’s own screenshot shortcuts and recording format, use [desktop settings](activity.md#shell-screenshot).

## `[screencast]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `default_monitor` | string or array of strings | `""` | Screen to preselect. Use an output name from `umbriel outputs` or a list in priority order. An empty string removes the preference. |
| `max_fps` | int | `0` | Frame rate limit for portal streams in frames per second. Zero adds no limit. |
| `chooser_cmd` | string | Installed `umbriel-share-picker` path | Shell command that asks what to share. An installation without the picker needs an external chooser. |

For example, prefer **DP-2** when docked and **eDP-1** otherwise:

```toml
[screencast]
default_monitor = ["DP-2", "eDP-1"]
max_fps = 30
```

The next time an app asks for one source and allows screens, the picker selects the first connected display in the list. If none match, it selects the focused screen or the only screen if focus is unknown. You still choose **Share** to start. Interactive screenshots ignore this preference. Requests for multiple sources start with nothing selected.

Apps can request a hidden pointer, one drawn into the picture or separate pointer data. Separate data requires PipeWire 1.4.8 or later. If unavailable, the pointer stays hidden for that request.

### Change the source

To switch screens or windows without restarting a share, select **one** screen or window and turn on **Allow changing the source with Umbriel actions**. The selected source starts sharing as soon as you choose **Share**. Shares with multiple sources stay fixed.

Use a [screencasting action](actions.md#screencasting) to select another source, follow focus or pause the stream. Umbriel asks you to confirm the first change. All changeable shares follow the same target, so following focus can expose a private window in several apps at once. To stop following without pausing, run `umbriel msg screencast-follow-stop`.

### Use another picker

`chooser_cmd` runs through `sh -c`. The command reads JSON on standard input. The preferred screen has `"default": true`; `"focused"` still describes the actual focus. After asking the user, the chooser prints a selection like this:

```json
{"selections":[{"kind":"monitor","output":"DP-1"}]}
```

Add `"dynamic": true` alongside `"selections"` to allow source changes. A disconnected selection cancels the request.

**Avoid returning a fixed selection without prompting.** A command that always prints this example shares the entire monitor even for a window-only request. It also replaces the picker for interactive screenshots unless you set `screenshot.cmd`.

## `[screenshot]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `cmd` | string | `""` | External screenshot command. The portal adds `--interactive` for interactive requests. Print the saved file’s path on the first line. When empty, interactive requests use the share picker and noninteractive requests capture the first output. |
| `color_pick_cmd` | string | `""` | External color picker. Print red, green and blue as three space-separated numbers from 0 to 1, for example `1 0.5 0`. When empty, the portal uses `slurp` to select a point. |

## Global shortcut approval

An app can ask to receive a shortcut while another window has focus. The app label is unverified. Review each shortcut ID, description and key combination. Press **Enter** on a physical keyboard to advance, then **Enter** on the final page to approve and remember. Another non-modifier key or a pointer click cancels. The app needs a new session to try again.

Run `umbriel global-shortcuts-configure` to open the shortcut editor if installed. Umbriel asks you to review changes before saving. [Overrides in Umbriel’s file](configuration.md#globalshortcuts-app-id) take priority. Shortcuts pause during input capture, locking, confirmation prompts, active submaps and inactive sessions. The focused app can also inhibit them.

Use `umbriel global-shortcuts --json` to [inspect assignments](umbriel-ipc.md#global-shortcuts). Run `umbriel global-shortcuts-revoke org.example.App` with the exact app ID or use `all` instead. Revocation closes matching sessions and cancels pending reviews without deleting your overrides.

## Input capture

An input-sharing app can request your keyboard, pointer or both. Check the request carefully: the app label is not verified. Press **Enter** on a physical keyboard to allow one session. If offered, **R** remembers permission for the lifetime shown, either until the app disconnects or until you revoke it. Another non-modifier key or a pointer click denies access.

Crossing a configured screen edge can send your input to the app instead of the local desktop. Press **Ctrl+Alt+Esc** on a physical keyboard to regain control. Locking the screen, leaving the session or closing the app also stops capture.

Input approval does not grant clipboard access. The portal supports separate clipboard consent with version 3 of Umbriel’s input capture protocol. This version of Umbriel offers version 2, so even a request that includes the clipboard starts with input only (`clipboard_enabled=false`). The portal does not support remote input injection.

List grants with `umbriel input-capture-permissions`. Use `umbriel input-capture-revoke <id>` or `umbriel input-capture-revoke all` to forget them and stop matching sessions. Durable grants live in `$XDG_STATE_HOME/umbriel/input-capture-permissions.json`, normally under `~/.local/state`. Keep restore tokens private. The [permission listing](umbriel-ipc.md#input-capture-permissions) never includes them.

## Idle and suspend

Apps can ask the portal to prevent idle actions or suspend while a request is open. This depends on the session’s power and screen saver services. Apps cannot prevent logout or user switching through this portal. To keep the screen awake yourself, use [Control Center](../power.md#keep-the-screen-awake).
