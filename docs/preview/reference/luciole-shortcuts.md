---
section: Luciole reference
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

| Key | What it controls |
| --- | --- |
| `administrator_access` | Administrator Access. Default `Alt+Shift+Return`. |
| `back` | Back. Default `Alt+Left`. |
| `cancel` | Cancel. Default `Escape`. |
| `clear_selection` | Clear Selection. Default `Escape`. |
| `close_pane` | Close Pane. Default `Ctrl+Alt+W`. |
| `close_tab` | Close Tab. Default `Ctrl+W`. |
| `close_window` | Close Window. Default `Ctrl+Shift+W`. |
| `context_menu` | Context Menu. Default `Menu` / `Shift+F10`. |
| `copy` | Copy. Default `Ctrl+C`. |
| `copy_target_path` | Copy Path. Default `Ctrl+Alt+C`. |
| `copy_target_uri` | Copy URI. Default `Ctrl+Alt+U`. |
| `create_file` | Create File. Default `Ctrl+Alt+N`. |
| `create_folder` | Create Folder. Default `Ctrl+Shift+N`. |
| `cut` | Cut. Default `Ctrl+X`. |
| `delete_permanently` | Delete Permanently. Default `Shift+Delete`. |
| `duplicate_tab` | Duplicate Tab. Default `Ctrl+Shift+D`. |
| `edit_location` | Edit Location. Default `Ctrl+L`. |
| `focus_next` | Focus Next. Default `Tab`. |
| `focus_previous` | Focus Previous. Default `Shift+Tab`. |
| `forward` | Forward. Default `Alt+Right`. |
| `fullscreen` | Fullscreen. Default `F11`. |
| `home_folder` | Home Folder. Default `Alt+Home`. |
| `invert_selection` | Invert Selection. Default `Ctrl+Shift+I`. |
| `keyboard_shortcuts` | Keyboard Shortcuts. Default `F1`. |
| `move_down` | Move Down. Default `Down`. |
| `move_first` | Move to First. Default `Home`. |
| `move_last` | Move to Last. Default `End`. |
| `move_left` | Move Left. Default `Left`. |
| `move_page_down` | Move Down One Page. Default `Page_Down`. |
| `move_page_up` | Move Up One Page. Default `Page_Up`. |
| `move_right` | Move Right. Default `Right`. |
| `move_up` | Move Up. Default `Up`. |
| `new_tab` | New Tab. Default `Ctrl+T`. |
| `new_window` | New Window. Default `Ctrl+N`. |
| `next_tab` | Next Tab. Default `Ctrl+Tab` / `Ctrl+Page_Down` / `Ctrl+Shift+Page_Down`. |
| `open` | Open. Default `Return` / `Alt+Down`. |
| `open_in_new_tab` | Open in New Tab. Default `Ctrl+Return`. |
| `open_in_new_tab_background` | Open in New Tab in Background. Default `Ctrl+Shift+Return`. |
| `open_in_new_window` | Open in New Window. Default `Shift+Return`. |
| `open_in_other_pane` | Open in Other Pane. Default `Ctrl+Alt+Return`. |
| `parent_folder` | Parent Folder. Default `BackSpace`. |
| `paste` | Paste. Default `Ctrl+V`. |
| `previous_tab` | Previous Tab. Default `Ctrl+Shift+Tab` / `Ctrl+Page_Up` / `Ctrl+Shift+Page_Up`. |
| `properties` | Properties. Default `Alt+Return`. |
| `quick_preview` | Quick Preview. Default `space`. |
| `quit` | Quit. Default `Ctrl+Q`. |
| `redo` | Redo. Default `Ctrl+Shift+Z`. |
| `refresh` | Refresh. Default `F5`. |
| `rename` | Rename. Default `F2`. |
| `reopen_tab` | Reopen Closed Tab. Default `Ctrl+Shift+T`. |
| `search` | Search. Default `Ctrl+F` / `Ctrl+K`. |
| `select_all` | Select All. Default `Ctrl+A`. |
| `select_pattern` | Select Pattern. Default `Ctrl+S`. |
| `select_tab_1` | Select Tab 1. Default `Alt+1`. |
| `select_tab_2` | Select Tab 2. Default `Alt+2`. |
| `select_tab_3` | Select Tab 3. Default `Alt+3`. |
| `select_tab_4` | Select Tab 4. Default `Alt+4`. |
| `select_tab_5` | Select Tab 5. Default `Alt+5`. |
| `select_tab_6` | Select Tab 6. Default `Alt+6`. |
| `select_tab_7` | Select Tab 7. Default `Alt+7`. |
| `select_tab_8` | Select Tab 8. Default `Alt+8`. |
| `select_tab_9` | Select Last Tab. Default `Alt+9`. |
| `settings` | Settings. Default `Ctrl+,`. |
| `split_view` | Split View. Default `F3`. |
| `switch_area` | Switch Area. Default `F6`. |
| `terminal` | Open Terminal. Default `F4`. |
| `toggle_hidden` | Show Hidden. Default `Ctrl+H`. |
| `toggle_preview` | Toggle Preview. Default `F8`. |
| `toggle_selection` | Toggle Selection. Default `Ctrl+space`. |
| `toggle_sidebar` | Toggle Sidebar. Default `F9`. |
| `trash` | Move to Trash (or confirmed Delete Permanently if unavailable). Default `Delete`. |
| `undo` | Undo. Default `Ctrl+Z`. |
| `up` | Up. Default `Alt+Up`. |
| `validate` | Validate. Default `Return` / `space`. |
| `view_grid` | Grid View. Default `Ctrl+1`. |
| `view_list` | List View. Default `Ctrl+2`. |
| `view_miller` | Column View. Default `Ctrl+3`. |
| `zoom_in` | Zoom In. Default `Ctrl+equal` / `Ctrl+plus` / `Ctrl+Shift+plus` / `Ctrl+KP_Add`. |
| `zoom_out` | Zoom Out. Default `Ctrl+minus` / `Ctrl+KP_Subtract`. |
| `zoom_reset` | Reset Zoom. Default `Ctrl+0` / `Ctrl+KP_0`. |
