---
section: Luciole
config: luciole
order: 2
icon: keyboard
label: File manager shortcuts
---

# File manager shortcuts

Press **F1** in Luciole to see the current shortcuts. To change one in the window, go to **Settings → Keybinds**. [Desktop shortcuts](shortcuts.md) apply across apps.

## `[browser.keybinds]`

Each action accepts a list of up to four shortcuts. To remove an action’s shortcuts, give it an empty list. For example, to open search with either **Ctrl + F** or **Ctrl + K**, use this entry.

```toml
[browser.keybinds]
search = ["Ctrl+F", "Ctrl+K"]
```

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `administrator_access` | string array | `["Alt+Shift+Return"]` | Administrator Access. |
| `back` | string array | `["Alt+Left"]` | Back. |
| `cancel` | string array | `["Escape"]` | Cancel. |
| `clear_selection` | string array | `["Escape"]` | Clear Selection. |
| `close_pane` | string array | `["Ctrl+Alt+W"]` | Close Pane. |
| `close_tab` | string array | `["Ctrl+W"]` | Close Tab. |
| `close_window` | string array | `["Ctrl+Shift+W"]` | Close Window. |
| `context_menu` | string array | `["Menu", "Shift+F10"]` | Context Menu. |
| `copy` | string array | `["Ctrl+C"]` | Copy. |
| `copy_target_path` | string array | `["Ctrl+Alt+C"]` | Copy Path. |
| `copy_target_uri` | string array | `["Ctrl+Alt+U"]` | Copy URI. |
| `create_file` | string array | `["Ctrl+Alt+N"]` | Create File. |
| `create_folder` | string array | `["Ctrl+Shift+N"]` | Create Folder. |
| `cut` | string array | `["Ctrl+X"]` | Cut. |
| `delete_permanently` | string array | `["Shift+Delete"]` | Delete Permanently. |
| `duplicate_tab` | string array | `["Ctrl+Shift+D"]` | Duplicate Tab. |
| `edit_location` | string array | `["Ctrl+L"]` | Edit Location. |
| `focus_next` | string array | `["Tab"]` | Focus Next. |
| `focus_previous` | string array | `["Shift+Tab"]` | Focus Previous. |
| `forward` | string array | `["Alt+Right"]` | Forward. |
| `fullscreen` | string array | `["F11"]` | Fullscreen. |
| `home_folder` | string array | `["Alt+Home"]` | Home Folder. |
| `invert_selection` | string array | `["Ctrl+Shift+I"]` | Invert Selection. |
| `keyboard_shortcuts` | string array | `["F1"]` | Keyboard Shortcuts. |
| `move_down` | string array | `["Down"]` | Move Down. |
| `move_first` | string array | `["Home"]` | Move to First. |
| `move_last` | string array | `["End"]` | Move to Last. |
| `move_left` | string array | `["Left"]` | Move Left. |
| `move_page_down` | string array | `["Page_Down"]` | Move Down One Page. |
| `move_page_up` | string array | `["Page_Up"]` | Move Up One Page. |
| `move_right` | string array | `["Right"]` | Move Right. |
| `move_up` | string array | `["Up"]` | Move Up. |
| `new_tab` | string array | `["Ctrl+T"]` | New Tab. |
| `new_window` | string array | `["Ctrl+N"]` | New Window. |
| `next_tab` | string array | `["Ctrl+Tab", "Ctrl+Page_Down", "Ctrl+Shift+Page_Down"]` | Next Tab. |
| `open` | string array | `["Return", "Alt+Down"]` | Open. |
| `open_in_new_tab` | string array | `["Ctrl+Return"]` | Open in New Tab. |
| `open_in_new_tab_background` | string array | `["Ctrl+Shift+Return"]` | Open in New Tab in Background. |
| `open_in_new_window` | string array | `["Shift+Return"]` | Open in New Window. |
| `open_in_other_pane` | string array | `["Ctrl+Alt+Return"]` | Open in Other Pane. |
| `parent_folder` | string array | `["BackSpace"]` | Parent Folder. |
| `paste` | string array | `["Ctrl+V"]` | Paste. |
| `previous_tab` | string array | `["Ctrl+Shift+Tab", "Ctrl+Page_Up", "Ctrl+Shift+Page_Up"]` | Previous Tab. |
| `properties` | string array | `["Alt+Return"]` | Properties. |
| `quick_preview` | string array | `["space"]` | Quick Preview. |
| `quit` | string array | `["Ctrl+Q"]` | Quit. |
| `redo` | string array | `["Ctrl+Shift+Z"]` | Redo. |
| `refresh` | string array | `["F5"]` | Refresh. |
| `rename` | string array | `["F2"]` | Rename. |
| `reopen_tab` | string array | `["Ctrl+Shift+T"]` | Reopen Closed Tab. |
| `search` | string array | `["Ctrl+F", "Ctrl+K"]` | Search. |
| `select_all` | string array | `["Ctrl+A"]` | Select All. |
| `select_pattern` | string array | `["Ctrl+S"]` | Select Pattern. |
| `select_tab_1` | string array | `["Alt+1"]` | Select Tab 1. |
| `select_tab_2` | string array | `["Alt+2"]` | Select Tab 2. |
| `select_tab_3` | string array | `["Alt+3"]` | Select Tab 3. |
| `select_tab_4` | string array | `["Alt+4"]` | Select Tab 4. |
| `select_tab_5` | string array | `["Alt+5"]` | Select Tab 5. |
| `select_tab_6` | string array | `["Alt+6"]` | Select Tab 6. |
| `select_tab_7` | string array | `["Alt+7"]` | Select Tab 7. |
| `select_tab_8` | string array | `["Alt+8"]` | Select Tab 8. |
| `select_tab_9` | string array | `["Alt+9"]` | Select Last Tab. |
| `settings` | string array | `["Ctrl+,"]` | Settings. |
| `split_view` | string array | `["F3"]` | Split View. |
| `switch_area` | string array | `["F6"]` | Switch Area. |
| `terminal` | string array | `["F4"]` | Open Terminal. |
| `toggle_hidden` | string array | `["Ctrl+H"]` | Show Hidden. |
| `toggle_preview` | string array | `["F8"]` | Toggle Preview. |
| `toggle_selection` | string array | `["Ctrl+space"]` | Toggle Selection. |
| `toggle_sidebar` | string array | `["F9"]` | Toggle Sidebar. |
| `trash` | string array | `["Delete"]` | Move to Trash (or confirmed Delete Permanently if unavailable). |
| `undo` | string array | `["Ctrl+Z"]` | Undo. |
| `up` | string array | `["Alt+Up"]` | Up. |
| `validate` | string array | `["Return", "space"]` | Validate. |
| `view_grid` | string array | `["Ctrl+1"]` | Grid View. |
| `view_list` | string array | `["Ctrl+2"]` | List View. |
| `view_miller` | string array | `["Ctrl+3"]` | Column View. |
| `zoom_in` | string array | `["Ctrl+equal", "Ctrl+plus", "Ctrl+Shift+plus", "Ctrl+KP_Add"]` | Zoom In. |
| `zoom_out` | string array | `["Ctrl+minus", "Ctrl+KP_Subtract"]` | Zoom Out. |
| `zoom_reset` | string array | `["Ctrl+0", "Ctrl+KP_0"]` | Reset Zoom. |
