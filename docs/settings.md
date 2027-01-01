---
section: Getting started
order: 4
icon: settings
label: Find and undo changes
references:
  Saved settings: reference/pollen/README.md#which-file-wins
  Language: reference/pollen/shell.md#shell.lang
---

# Find a setting or undo a change

You can search for a setting without knowing which page it’s on. For example, try changing the language of the menus.

## Find a setting

1. Right-click an empty part of the bar to open [Control Center](controls.md), then open **Settings**.
2. Click **Search settings** and type **language**.
3. Open **Desktop language** and choose a language from the list. Choose **System language** to follow the language of your computer.

If a translation is missing, you may still see some words in English.

![Settings open on Look & Feel, with the search field at the top and the categories on the left.](assets/settings-appearance.webp)

Each category opens on the settings most people need. Select a heading with a down arrow to reveal the rest of that section. Select it again to hide them. To keep every section open, turn on **Always show all settings** under **Look & Feel → Appearance**.

Use the arrows at the top, your mouse’s **Back** and **Forward** buttons, or **Alt + Left** and **Alt + Right** to revisit pages.

Hover over a slider and turn the mouse wheel to adjust it one step at a time. To scroll the page, start scrolling outside the slider.

Settings picks up desktop, Umbriel and display changes while it is open. Finish editing a field, rule or shortcut and keep or discard pending display changes to see the latest values. If another app changed the same setting, choose **Discard** to load its value before editing again.

If the desktop can’t save a change or reset, choose **Retry** to try again or **Discard** to reload the saved values. Other desktop settings stay read-only until you resolve the error.

If Settings can’t display a configured value, it leaves that option read-only. Editing other options or resetting the page won’t overwrite it.

**Interface rounding scale** applies to Settings, panels, bars, controls and media covers. At 100% each uses its usual shape, including any corner sizes you set for bars. Choose 50% to halve those radii or 0% for square corners. Desktop widgets keep their own rounding, and profile pictures stay circular.

The palette, border toggles and text size also apply to Settings and the desktop.

In **Night Light & Color**, the day temperature stays at least 100 K above the night temperature. Moving one slider past that limit moves the other one too.

## Match the login screen to your desktop

In **Settings → Power & Security → Login Screen**, set **Preferred display** to choose which screen receives keyboard input when you lock. **Automatic** uses the first active display. Click any prompt to switch screens.

Turn on **Match desktop appearance** to use the same display at sign-in. Anyone at the computer can see a copy of your wallpapers before signing in. This includes new wallpapers you choose while sharing is on.

An administrator approves which account shares its appearance. While that account is active locally, Pollen updates the copy automatically. The login screen uses the wallpaper for each display, colors, interface font and size, pointer theme and size, corner rounding, panel transparency and blur. Administrator settings take priority. Password masking stays under administrator control.

Settings copies the pointer images when you turn on matching or change your pointer in Look & Feel. If matching was already on before you upgraded, open **Login Screen** once to refresh the pointer. The lock screen always uses your own session’s pointer and appearance, even when matching is off.

Pollen also saves the current display layout when you turn on matching and when you choose **Keep changes** in Displays. Previews and reverted changes stay private to your session. If your administrator has set up the login screen to use the shared layout, it next appears with the same enabled displays, resolution, refresh rate, scale, rotation and positions. If you connect a different set of monitors, Umbriel arranges them automatically.

To switch accounts, turn on matching from the new account. To remove the shared copy, turn matching off or choose **Stop sharing** from another account. Both changes require administrator approval. Your original images stay in place.

## Start applications at sign-in

Open **Settings → System → Startup & Session**. Choose **Add application** to search installed apps or **Add command** to enter a shell command. Drag entries or use the arrows to change the order. Umbriel starts the entries in that order at your next sign-in, without waiting for each app to finish.

Settings saves the whole list as an [Umbriel override](reference/umbriel/README.md#general) for `general.autostart`. The reset arrow beside the page name restores the list from `config.toml` along with the other settings on this page.

Apps can also install XDG autostart entries. These run independently of the list in Settings, so adding the same app there can start it twice. Restarting Desktop doesn’t run startup apps again.

To disable a system entry for your account, copy its `.desktop` file from `/etc/xdg/autostart/` to `~/.config/autostart/` and set `Hidden=true` under `[Desktop Entry]`. Keep the same filename so your copy takes precedence. Remove your copy to use the system entry again.

## Set environment variables

Open **Settings → System → Startup & Session** and choose **Add variable**. Sign out and back in to apply changes. The table shows values in plain text, so keep secrets out of it. Apps receive the text exactly as entered, including `$HOME` or `~`.

Open **Edit variable** and choose **Remove variable** to delete a variable added in Settings. For a variable defined in [Umbriel’s configuration](reference/umbriel/README.md#environment), **Reset variable** restores the original value. To remove it entirely, delete its entry from `[environment]` in that configuration.

To check what Settings received at launch, choose **View inherited variables**. Search by name and use the eye button to reveal a value. Other apps may have different values.

## Manage local users

Open **Settings → System → Users** or select your name in the sidebar. Under **Your account**, choose **Edit name**, **Change picture** or **Change password**. Your username stays the same when you edit your full name.

**Change picture** uses one image for the desktop and login screen. If you already have a separate desktop picture, Pollen keeps it until you successfully change your account picture. Without AccountsService you can still choose a desktop picture. The reset button beside **Users** clears your desktop picture override and leaves user accounts alone.

Choose **Add user** to set a full name, username and password. New users have standard access unless you turn on **Administrator**. Your computer may ask for administrator approval.

Under **Other users**, choose **Manage** to edit an account or change its type. **Remove user** asks for confirmation and keeps the home folder and files. Your own account can’t be removed. At least one unlocked administrator must remain.

## Set the clock and time zone

Open **Settings → System → Region & Time**. Next to **Time zone**, choose **Change** and search for a city or region. Each result shows its local time and UTC offset.

Turn on **Automatic time** to keep the clock synchronized over the network. To set it yourself, turn off **Automatic time**, choose **Set date and time** and enter the local time for the selected zone. Your computer may ask you to authorize the change.

System clock controls require a service that provides `org.freedesktop.timedate1`. You can always change the desktop language and clock and date formats separately. Resetting this page leaves the system clock and time zone alone.

For a second time zone on the bar, [add another clock](bar.md#show-two-time-zones).

## If you can’t find an option

Clear the search box to browse by category again. Settings leaves out rarely used options, such as turning off or restyling a single window animation. You can set those in the [configuration files](reference/README.md).

Options marked **Not connected yet** don’t do anything in this version.

For an item on the bar, such as a clock, click it with the middle mouse button to open its settings. You can also find it under [Bar Widgets](bar.md).

## Undo your changes

Anything you’ve changed shows a reset arrow beside its name. Select the arrow beside a section or page to reset all of it, including the settings that are folded away. After resetting a section, choose **Undo** in the message that follows to get your values back. The arrow disappears when everything is back to its default.

Resetting a page brings back its default values. If you also change settings by hand, the values from your configuration files take priority over the defaults.
