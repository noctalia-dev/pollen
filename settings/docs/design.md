# Design and implementation

## Information architecture

The overview and five task-oriented hubs are the primary navigation:
**Look & feel**, **Windows & spaces**, **Input & shortcuts**,
**Displays & sound**, and **System & apps**. Pages belong to the user task,
not the repository implementing the feature. The Look & feel hub further
groups visual identity, desktop surfaces and desktop experience. Bars, dock,
desktop widgets, floating panels, launcher/switcher and control center have
their own focused pages instead of sharing an unrelated settings bucket.

Breadcrumbs, history, related-setting links, global search, and the global
Advanced toggle provide several ways to reach a setting. Advanced options
are mixed into their original groups when revealed; they are not a second
hierarchy. Entity management (bars, widgets, bindings, application defaults)
uses dedicated layouts rather than treating everything as a scalar field.

A bar's default configuration is edited separately from its per-monitor
overrides. Editing one field in an override does not copy the entire base
profile. Widget sections contain named widget instances; a drag can move an
instance between sections in one local model operation. The desktop widgets
editor manages a different collection and uses the desktop-widget catalog.

## Source of truth

The prototype was developed against the neighboring Noctalia, Umbriel,
Luciole, Noctalia Greeter and portal repositories. Its product boundaries and
future setting ownership follow `../plans/PLAN.md` and
`../plans/START_SEQUENCE.md`.

- `lib/` is an unmodified snapshot of Noctalia's reusable native toolkit
  (including the Tabler font). It is temporary until the monorepo uses one
  shared UI library.
- `assets/Pollen.json` is the supplied Pollen palette from
  `../pollen-colors/noctalia/Pollen.json`; the application mark originates
  from `../pollen-branding/pollen-logo.svg`. The contrast-adapted light/dark
  rasters use the same original mark.
- `src/surface_settings.inc` projects the fields in Noctalia's bar, dock and
  monitor setting registries. The defaults come from **an isolated empty
  configuration** via `noctalia config export full --credentials omit`.
  The two auto-hide booleans appear as one UI choice. Length and optional
  radius controls retain their distinct semantics.
- `src/shell_settings.inc` projects direct settings registry entries with
  actual English labels, descriptions, defaults, control kinds, numeric
  ranges and their advanced flags. The curated catalog supplies more
  specialized controls and user-oriented group placement.
- `src/widget_settings.inc` and `src/desktop_widget_settings.inc` project
  supported typed fields and their defaults from the bar and desktop widget
  definitions. Their inspectors retain independent instance state.
- `src/compositor_settings.inc` projects supported scalar entries from
  Umbriel's `config schema --json` including actual defaults and enum values.
- `src/bindings_data.inc` snapshots Umbriel's `examples/config.toml` and
  the `ActionSpec` registry in `src/config/keybind_parse.cpp`. The binding
  editor does not attempt to run commands or install shortcuts.
  While a chord recorder listens, the window uses the native Wayland
  keyboard-shortcuts-inhibit protocol. It releases the request after the
  captured chord is released, on focus loss, or when the editor is dismissed.
  Compositor policy and explicitly exempt bindings remain in effect.

The snapshot scripts in `tools/` are development-time tools; the package
does not depend on a neighboring source checkout at runtime. Never export
the real user configuration to refresh these snapshots. Use an isolated
empty HOME, XDG_CONFIG_HOME, XDG_STATE_HOME and XDG_CACHE_HOME.

## Application structure

- `catalog.*`: typed definitions, source ownership, search index and local
  values; per-bar/monitor, per-widget and display draft state.
- `bindings.*`: editable binding collection, trigger normalization and
  conflict checks, source-derived action catalog.
- `settings_window.cpp`: window, event routing, overview, hubs, general
  controls, search and navigation.
- `settings_window_widgets.cpp`: bar/dock object management, widget
  placement, drag-and-drop, in-window picker and inspectors.
- `settings_window_bindings.cpp`: binding list and editor.
- `preview.*`: procedural UI previews; no desktop capture is involved.
- `decoration.*`: xdg-decoration negotiation and lifetime management.
- `tests/model_test.cpp`: validation, search, binding changes, bar inheritance,
  cross-section widget moves, desktop widgets and display rollback.

## Boundaries

The catalog is source-derived and substantially broader than the initial
hand-curated set, but this remains a first UI iteration. Some complex
Noctalia editors (capsule groups, plugin-specific fields, dynamic notification
filters, arbitrary idle/session action collections and live widget geometry)
and Umbriel structured rule/effect/output schemas still need dedicated UX
rather than an indiscriminate scalar dump. Sample apps, display modes,
devices, wallpapers and service states are deliberately local fixtures.
The prototype does not claim exhaustive feature parity or real system
configuration support.

Actual integration must preserve the owner-per-setting rule. Replace model
mutations with owner-specific validation, configuration-origin/read-only
handling, then acknowledgement/error reporting. Display rollback belongs
to the compositor owner when integrated, not the settings process.
