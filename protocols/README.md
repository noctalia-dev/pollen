# Protocols

Protocols shared by more than one component, used only at build time. A protocol used by one component lives in that component.

- `wayland/`: Wayland protocol XML files shared by more than one component.
- `umbriel-ipc/`: Umbriel's control socket client (`pollen::umbriel::ipc`).
- `pollen-desktop-ipc/`: `pollen-desktop`'s control socket client (`pollen::desktop::ipc`): `config-dump`, `config-overrides`, `config-reload`, `icon-theme`, `palettes`, and `templates`.
