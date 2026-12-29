---
section: Luciole
config: luciole
order: 1
icon: folder
label: File manager
---

# File manager preferences

Luciole stores folder views, file handling and its [shortcuts](luciole-shortcuts.md) together. The [file manager palette](luciole-colors.md) has its own file.

## Which file wins?

Write your preferences in `~/.config/luciole/config.toml`. Luciole loads `~/.config/luciole/settings.toml` afterward. To restore a value from your file, reset the corresponding choice in [Luciole’s Settings](../file-settings.md).

To check a file before using it, run `luciole config validate` followed by the path to the file.

## `[browser]`

Use a single table for these keys, including the ones for Open and Save dialogs. For example, to start in a grid with folders first, use these values.

```toml
[browser]
view_mode = "grid"
directories_first = true
```

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `accessed_column_width` | int | `156` | Width of the accessed column. |
| `activation_mode` | enum | `"double_click"` | Open items with `single_click` or `double_click`. |
| `album_column_width` | int | `148` | Width of the album column. |
| `always_show_full_path` | bool | `false` | Show the current folder's absolute path or location URI in an editable field. Applies live. |
| `always_show_status_bar` | bool | `false` | Keep the status bar visible when idle, showing item count and free space. |
| `always_show_tab_bar` | bool | `true` | Keep the tab bar visible with a single tab. |
| `archive_compression_level` | enum | `"balanced"` | Compression preselected for new archives: `fast`, `balanced` or `maximum`. |
| `archive_format` | enum | `"zip"` | Format preselected when compressing: `zip`, `tar`, `tar_gzip`, `tar_bzip2`, `tar_zstd`, `tar_xz` or `seven_zip`. |
| `artist_column_width` | int | `132` | Width of the artist column. |
| `aspect_ratio_column_width` | int | `104` | Width of the aspect ratio column. |
| `audio_codec_column_width` | int | `120` | Width of the audio codec column. |
| `background_opacity` | float | `1.0` | `0` (clear) to `1` (opaque) for the window background. Menus and dialogs stay opaque. |
| `bit_rate_column_width` | int | `112` | Width of the bit rate column. |
| `browse_archives` | bool | `true` | Open browses supported archives in Luciole. `false` opens them in the default application. **Browse Archive** stays in the context menu. |
| `calculate_folder_sizes` | bool | `true` | Calculate folder sizes in the background for the List view Size column, sorting by Size and the preview's Contents row, and when Properties opens. `false` leaves them empty and Properties shows **Calculate**. |
| `center_tabs` | bool | `false` | Group tabs in the middle of the tab bar instead of at its leading edge. |
| `chooser_directories_first` | bool | `true` | Show folders before files in Open and Save dialogs. |
| `chooser_grid_icon_size` | int | `96` | Grid icon size in Open and Save dialogs. |
| `chooser_hidden_last` | bool | `false` | Show hidden entries last in Open and Save dialogs. |
| `chooser_list_icon_size` | int | `0` | List icon size in Open and Save dialogs. |
| `chooser_show_hidden` | bool | `false` | Show hidden items in file picker windows. |
| `chooser_show_preview` | bool | `false` | Show the side preview in file picker windows. Toggling it there changes only this key. |
| `chooser_sort_by` | enum | `"name"` | Column used to sort items in Open and Save dialogs. |
| `chooser_sort_descending` | bool | `false` | Reverse the sort order in Open and Save dialogs. |
| `chooser_start_folder` | enum | `"home"` | Start the file picker in `home` or the `last` folder used. A folder suggested by the app takes priority. |
| `chooser_view_mode` | enum | `"list"` | `"list"`, `"grid"`, `"miller"`. Kept apart from `view_mode`. In Columns, a selected folder is what a folder picker returns and where a save goes. |
| `color_scheme` | enum | `"auto"` | Choose `auto`, `light` or `dark`. See [file manager colors](luciole-colors.md). |
| `color_space_column_width` | int | `112` | Width of the color space column. |
| `column_order` | enum array | `["type", "size", "modified", "accessed", "created", "owner", "group", "permissions", "location", "items"]` | List of column names in display order. Include `type`, `size` and `modified`. Media columns are `dimensions`, `duration`, `bit_rate`, `audio_codec`, `video_codec`, `date_photographed`, `width`, `height`, `orientation`, `album`, `artist`, `genre`, `release_year`, `track`, `aspect_ratio`, `color_space`, `frame_rate`, `pixel_format`. |
| `compact_menus` | bool | `true` | Use shorter context menu rows with caption-size text. Disabling adds padding and uses body-size text. |
| `confirm_drive_removal` | bool | `true` | Ask before Safely Remove, Eject or Unmount from the sidebar or its context menu. |
| `confirm_permanent_deletion` | bool | `true` | Ask before permanently deleting, including `Shift+Delete` and selections in Trash. Empty Trash and unavailable-Trash selections always ask. |
| `context_menu_icons` | bool | `true` | Show action icons at the start of context menu rows. Disabling removes the icon column only. |
| `corner_radius_scale` | float | `1.0` | `0` (square) to `2` (extra rounded), scaling every corner radius. Applies live. |
| `created_column_width` | int | `156` | Width of the created column. |
| `date_format` | enum | `"iso"` | `"iso"` (`2026-12-03 19:34`), `"friendly"` (`Today, 05:05`, `Yesterday, 19:34`, `Nov 10, 07:15`, `Aug 9, 2025`), or `"relative"` (`5 minutes ago`, `Yesterday`, `3 weeks ago`) in file lists, Grid captions and archives. Tooltips, Properties, Preview and transfer conflict dialogs keep exact dates. |
| `date_photographed_column_width` | int | `156` | Width of the date photographed column. |
| `density` | enum | `"compact"` | `"compact"`, `"comfortable"`. |
| `dimensions_column_width` | int | `128` | Width of the dimensions column. |
| `directories_first` | bool | `true` | List folders before files. |
| `disk_usage_limit` | int | `2000000` | Maximum items in a Disk Usage scan. Use `10000`, `100000`, `1000000`, `2000000`, `10000000` or `0` for no limit. |
| `drop_action` | enum | `"menu"` | Choose `menu`, `copy` or `move` for a drop without a modifier key. |
| `duration_column_width` | int | `112` | Width of the duration column. |
| `expandable_folders` | bool | `false` | Expand folders within List view. |
| `filename_truncation` | enum | `"middle"` | `"middle"` keeps both ends of long names. `"end"` keeps the beginning. Grid keeps two-line wrapping. |
| `folder_size_limit` | int | `1000000` | Maximum items counted per folder for the Size column and preview. Use `10000`, `100000`, `1000000`, `10000000` or `0` for no limit. A partial size starts with `≥`. |
| `frame_rate_column_width` | int | `104` | Width of the frame rate column. |
| `genre_column_width` | int | `120` | Width of the genre column. |
| `grid_icon_size` | int | `96` | Icon size for grid view. Choose `32`, `48`, `64`, `80`, `96`, `128`, `160`, `192`, `256`. |
| `group_by` | enum | `"none"` | `"none"`, `"type"`, `"modified"`. List/Grid headings, with sorting inside each group. Follows optional per-folder saving. Columns and file pickers stay ungrouped. |
| `group_column_width` | int | `128` | Width of the group column. |
| `height_column_width` | int | `96` | Width of the height column. |
| `hidden_last` | bool | `false` | Sort shown hidden items after visible ones. `directories_first` applies within each group. |
| `items_column_width` | int | `96` | Width of the items column. |
| `list_icon_size` | int | `0` | List icon size. Choose `16`, `20`, `24`, `28`, `32`, `40`, `48` or `64`. Use `0` for the default of `32`. |
| `location_column_width` | int | `260` | Width of the location column. |
| `miller_column_width` | int | `260` | Preferred column width, integer `180` through `800`. Individual columns can keep their own width. |
| `miller_icon_size` | int | `0` | Icon size in columns. Use `0` to follow the density setting or choose one of the sizes for `list_icon_size`. |
| `miller_show_parents` | bool | `true` | Include parent folders when entering Column view. |
| `modified_column_width` | int | `156` | Width of the modified column. |
| `name_column_width` | int | `0` | Width of the name column. Default `0` (automatic). |
| `operations_button` | enum | `"always"` | Show the File Operations button `"always"`, `"busy"` (while a job runs or a failed one is listed) or `"never"`. The main menu still opens File Operations. |
| `orientation_column_width` | int | `152` | Width of the orientation column. |
| `owner_column_width` | int | `128` | Width of the owner column. |
| `permissions_column_width` | int | `112` | Width of the permissions column. |
| `pixel_format_column_width` | int | `120` | Width of the pixel format column. |
| `preview_width` | int | `320` | Width of the preview pane in logical pixels, from `208` to `800`. |
| `reduce_animations` | bool | `false` | Skip animated transitions (entries fading in, smooth scrolling, the sidebar drawer). Applies live. |
| `release_year_column_width` | int | `96` | Width of the release year column. |
| `remember_folder_views` | bool | `false` | Remember the view and sorting for each folder. |
| `remember_recent` | bool | `true` | Add files opened or picked in Luciole to the shared recent files list. |
| `restore_last_window` | bool | `false` | Reopen the tabs of the last closed window, once, in a new window or at startup without a location. |
| `selection_gutters` | bool | `true` | Keep visible gaps between adjacent selected tiles. Disable for one connected selection block. |
| `show_accessed_column` | bool | `false` | Show the accessed column in list view. |
| `show_album_column` | bool | `false` | Show the album column in list view. |
| `show_artist_column` | bool | `false` | Show the artist column in list view. |
| `show_aspect_ratio_column` | bool | `false` | Show the aspect ratio column in list view. |
| `show_audio_codec_column` | bool | `false` | Show the audio codec column in list view. |
| `show_backups` | bool | `true` | Non-directory backup names ending in `~`. |
| `show_bit_rate_column` | bool | `false` | Show the bit rate column in list view. |
| `show_close_buttons` | bool | `true` | Show close buttons on tabs, dialogs, panes, the preview and archives. Window controls, `Escape` and Close/Cancel still work when hidden. |
| `show_color_space_column` | bool | `false` | Show the color space column in list view. |
| `show_created_column` | bool | `false` | Show the created column in list view. |
| `show_date_photographed_column` | bool | `false` | Show the date photographed column in list view. |
| `show_dimensions_column` | bool | `false` | Show the dimensions column in list view. |
| `show_drives` | bool | `true` | Show drives, removable devices and network shares in the sidebar. |
| `show_duration_column` | bool | `false` | Show the duration column in list view. |
| `show_emblems` | bool | `true` | File emblems. |
| `show_file_tooltips` | bool | `true` | Show name, type, size and modified date when hovering files. |
| `show_folder_in_title` | bool | `true` | Title each browser window after the folder its active pane shows (`Downloads - Luciole`). Disable to title every window `Luciole`. File picker windows keep their own title. Open windows switch live. |
| `show_frame_rate_column` | bool | `false` | Show the frame rate column in list view. |
| `show_genre_column` | bool | `false` | Show the genre column in list view. |
| `show_group_column` | bool | `false` | Show the group column in list view. |
| `show_height_column` | bool | `false` | Show the height column in list view. |
| `show_hidden` | bool | `false` | Show hidden files and folders. |
| `show_items_column` | bool | `false` | Show the items column in list view. |
| `show_location_column` | bool | `false` | Show the location column in list view. |
| `show_modified_caption` | bool | `false` | Modified-time caption in Grid view. |
| `show_modified_column` | bool | `true` | Show the modified column in list view. |
| `show_network` | bool | `true` | Show Network in the sidebar. |
| `show_new_folder_button` | bool | `true` | Show the New Folder button in the toolbar. File pickers always show it, and `Ctrl+Shift+N` and the folder background menu still create folders. |
| `show_orientation_column` | bool | `false` | Show the orientation column in list view. |
| `show_owner_column` | bool | `false` | Show the owner column in list view. |
| `show_parent_button` | bool | `true` | Show the parent folder button in the toolbar. `Alt+Up` and the breadcrumbs still go up. |
| `show_permanent_deletion` | bool | `false` | Also show Delete Permanently where Move to Trash is available. Unavailable-Trash selections always offer Delete Permanently. |
| `show_permissions_column` | bool | `false` | Show the permissions column in list view. |
| `show_pixel_format_column` | bool | `false` | Show the pixel format column in list view. |
| `show_preview` | bool | `true` | Open the preview pane when there is room. |
| `show_recent` | bool | `true` | Show Recent in the sidebar when the system can list recent files. |
| `show_release_year_column` | bool | `false` | Show the release year column in list view. |
| `show_search_field` | bool | `true` | Keep the search/filter field visible in the toolbar. When hidden, `Ctrl+F`, Search Files and direct typing still reveal it while active. |
| `show_sidebar` | bool | `true` | Show the docked sidebar in wide windows. Narrow windows use a temporary drawer. |
| `show_sidebar_button` | bool | `true` | Show the sidebar button in the toolbar. The main menu and its shortcut still toggle the sidebar. |
| `show_size_caption` | bool | `false` | Size caption in Grid view. |
| `show_size_column` | bool | `true` | Show the size column in list view. |
| `show_sort_button` | bool | `true` | Show the sort button in the toolbar. The main menu and the folder background menu still sort. |
| `show_track_column` | bool | `false` | Show the track column in list view. |
| `show_type_caption` | bool | `false` | Type caption in Grid view. |
| `show_type_column` | bool | `true` | Show the type column in list view. |
| `show_video_codec_column` | bool | `false` | Show the video codec column in list view. |
| `show_view_switch` | bool | `true` | Show the Grid/List/Columns switch in the toolbar. The main menu and `Ctrl+1`/`2`/`3` still switch views. |
| `show_window_controls` | bool | `true` | Show Luciole’s window buttons. Turn off to hide them and request no title bar. Tab and pane close buttons have their own setting. |
| `show_width_column` | bool | `false` | Show the width column in list view. |
| `sidebar_tree` | bool | `false` | Sidebar folder tree. |
| `sidebar_width` | int | `206` | Integer `160` through `400`. |
| `single_click_location_edit` | bool | `false` | When breadcrumbs are shown, edit the path with a single click on the current breadcrumb or unused space. |
| `single_window` | bool | `false` | Open new folders as tabs in a single window. |
| `size_column_width` | int | `118` | Width of the size column. |
| `sort_by` | enum | `"name"` | `"name"`, `"type"`, `"size"`, `"modified"`, `"accessed"`, `"created"`, `"owner"`, `"group"`, `"permissions"`, `"location"`, `"items"`, or any media column from `column_order`. |
| `sort_descending` | bool | `false` | Reverse sort direction. |
| `switch_to_new_tab` | bool | `true` | Switch to a folder opened in a new tab. Disable to keep browsing the current tab. |
| `tabs_per_pane` | bool | `true` | Give each pane its own tabs. `false` splits individual tabs instead. |
| `terminal_command` | string | `""` | Terminal command with optional arguments, for example `"foot"`. Empty uses `$TERMINAL`, then automatic discovery. |
| `thumbnail_cache_mib` | int | `1024` | Integer `16` through `8192`. Bounds the whole shared cache, oldest thumbnails pruned first. |
| `thumbnail_checkerboard` | bool | `true` | Show a checkerboard behind transparent areas of thumbnails. |
| `thumbnail_max_file_mib` | int | `64` | Thumbnail source limit, integer `1` through `1024`. Does not limit video or audio files. |
| `thumbnail_policy` | enum | `"local"` | Choose `never`, `local` or `all` for thumbnail previews. |
| `time_format` | enum | `"24h"` | `"24h"` (`19:34`) or `"12h"` (`7:34 PM`) clock for file timestamps across views, tooltips, Properties, Preview and conflict dialogs. |
| `toolbar_order` | enum array | `["sidebar", "back", "forward", "parent", "location", "search", "new_folder", "empty_trash", "sort", "view", "operations", "menu"]` | Toolbar items left to right, from `"sidebar"`, `"back"`, `"forward"`, `"parent"`, `"location"`, `"search"`, `"new_folder"`, `"empty_trash"`, `"sort"`, `"view"`, `"operations"` and `"menu"`. Omitted ones follow in that order. `empty_trash` shows only in Trash. |
| `track_column_width` | int | `80` | Width of the track column. |
| `type_column_width` | int | `152` | Width of the type column. |
| `typing_mode` | enum | `"search"` | `"search"` searches filenames recursively. `"filter"` filters the current folder only. `"typeahead"` selects names. |
| `use_ssd` | bool | `true` | Let the compositor choose who draws the frame when window controls are on. Set to `false` to request buttons in the tab strip. |
| `video_codec_column_width` | int | `120` | Width of the video codec column. |
| `view_mode` | enum | `"list"` | Start in `list`, `grid` or `miller` (columns) view. |
| `width_column_width` | int | `96` | Width of the width column. |
