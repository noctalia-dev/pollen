# Protocols

Protocols shared by more than one component, used only at build time. A protocol used by one component lives in that component.

- `wayland/`: Wayland protocol XML files.
- `umbriel-ipc/`: Umbriel's control socket: its socket path, command and event names, and the client each program that talks to Umbriel builds in.
