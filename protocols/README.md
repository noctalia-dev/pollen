# Protocols

Protocols shared by more than one component, used only at build time. A protocol used by one component lives in that component.

- `wayland/`: Wayland protocol XML files shared by more than one component.
- `ipc/`: the socket transport behind both control socket clients, plus shared D-Bus names for accounts and authorization errors.
- `umbriel-ipc/`: Umbriel's control socket client (`pollen::umbriel::ipc`).
- `pollen-desktop-ipc/`: `pollen-desktop`'s control socket client (`pollen::desktop::ipc`). Command names are declared in `commands.h`.
