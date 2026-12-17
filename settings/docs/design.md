# Design and implementation

## Information architecture

Settings opens on **Look & feel**. The five other categories are
**Desktop & panels**, **Windows & spaces**, **Input & shortcuts**,
**Displays & sound** and **System & apps**. Each category groups pages
by task and has a header illustrated with the current palette.
Breadcrumbs link pages to their category. History starts at the initial
destination, including when a page is selected on the command line.

The prototype groups options by task. Longer pages open one section at
a time by default. Search opens the matching section or tab and highlights
the control. Options that depend on a choice, such as a window layout,
appear when that choice is active.

The profile in the sidebar uses the account details read at startup.
The prototype reads the current user's name and icon through
AccountsService. Local fallbacks include the login name, a face image in
the home directory and initials. Choosing a picture changes the in-memory
profile. Resetting the page restores the original values.

A bar's per-monitor overrides inherit unchanged fields from the base bar.
Its section tabs stay below the monitor selector across all sections.
You can move a bar widget between sections in one operation.

**Desktop widgets** and **Lock & login screens** each have an **Edit
widgets** button. The lock screen button appears when both the lock
screen and its widgets are enabled. Both buttons explain that the
external editor is unavailable in the prototype. The sign-in screen
has a separate option to match the desktop appearance.

## Sources

The prototype explores the goals in [Scope](../../SCOPE.md). Package
boundaries are documented in [Architecture](../../ARCHITECTURE.md).

- Settings links to the [shared toolkit](../../toolkit/) through Meson's
  `toolkit_dep`. The toolkit owns the controls, rendering, icon font,
  palette roles and translation service.
- [The English catalog](../assets/translations/en.json) supplies the UI
  text and the fallback for other languages. Add each language file beside
  it, list its code under `shell.lang` in `src/catalog.cpp` and add its
  native name under `settings.languages` in `en.json`. An empty code
  follows the system language.
- [The Pollen palette](../../brand/colors/shell/Pollen.json) supplies the
  initial colors. The other built-in colors in `src/palettes.h` come from
  the light and dark modes in
  `noctalia/src/theme/builtin_palettes.cpp`.
- The profile and file selection controls use the image and folder options
  in `noctalia/src/shell/settings/settings_registry_shell.cpp` and
  `noctalia/src/shell/settings/path_browse.cpp` as references.
- The widget editor buttons and sign-in appearance option follow
  `noctalia/src/shell/settings/settings_window_scene.cpp`.
- `src/surface_settings.inc` projects the fields in Noctalia's bar, dock and
  monitor setting registries. The defaults come from **an isolated empty
  configuration** via `noctalia config export full --credentials omit`.
  The two auto-hide booleans appear as one UI choice. Length and optional
  radius controls retain their distinct semantics.
- `src/shell_settings.inc` projects direct settings registry entries with
  defaults, control kinds and numeric ranges. The generator updates the
  English field labels, descriptions and groups in the translation catalog.
  The curated catalog supplies specialized controls and group placement.
- `src/widget_settings.inc` and `src/desktop_widget_settings.inc` project
  supported typed fields and their defaults from the bar and desktop widget
  definitions. Each bar widget keeps its own settings.
- `src/compositor_settings.inc` projects supported scalar entries from
  Umbriel's `config schema --json` including actual defaults and enum values.
- `src/bindings_data.inc` snapshots Umbriel's `examples/config.toml` and
  the `ActionSpec` registry in `src/config/keybind_parse.cpp`. The binding
  editor does not attempt to run commands or install shortcuts.
  While a chord recorder listens, the window uses the native Wayland
  keyboard-shortcuts-inhibit protocol. It releases the request after the
  captured chord is released, on focus loss, or when the editor is dismissed.
  Compositor policy and explicitly exempt bindings remain in effect.

## Regenerating assets and settings

The application builds from the checked-in files. Both generators run
in Node.js from the repository root inside `nix develop`.

- Edit `settings/tools/generate-banners.js` and run `just banners`. The six SVGs in
  `assets/banners/` share one canvas and palette. Each filename matches
  its category ID. This command uses only Node.js built-ins.
- To refresh the six catalog snapshots, run `npm ci --prefix settings/tools` once
  to install the TOML parser. Use a fresh `defaults.toml` from
  `noctalia config export full --credentials omit` and a `schema.json`
  from `umbriel config schema --json`. Run the exports in a private
  D-Bus session with an empty home and disposable XDG runtime, config,
  cache, data and state directories.

With the two source checkouts beside `pollen/`, run
`just snapshots defaults.toml schema.json`. To compare the snapshots
without writing any files, run
`node settings/tools/snapshot.js --check ../noctalia ../umbriel defaults.toml schema.json`.

## Application structure

- `catalog.cpp`, `compositor.cpp` and `desktop.cpp` define controls.
  `model.cpp` handles page metadata, search, validation and draft settings.
  `collections.cpp` manages ordered rules, scratchpads and device overrides.
- `profile.cpp` reads the current account. `settings_window_picker.cpp`
  hosts the widget and file dialogs. A virtual grid loads thumbnails for
  the visible part of the current folder.
- `settings_window.cpp` handles navigation and input. Pages and controls
  live in `settings_window_pages.cpp` and `settings_window_controls.cpp`.
  Bar widgets and keyboard shortcuts have dedicated editors.
- `banner.cpp` applies the current palette to each SVG and lays out the
  title and description as native text on category pages. `preview.cpp`
  draws the window layout switcher diagrams.
- `tests/model_test.cpp` exercises search, reset, rule editing, widgets,
  keyboard shortcuts, display rollback and profile isolation.

## Boundaries

Sample applications, devices, display modes and service states are local
fixtures. The prototype covers a subset of the structured effect and rule
options. Plugin-specific editors and live settings integration remain
outside the mockup. No settings or account changes are written to disk.
