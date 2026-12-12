# Architecture

## Processes

## Ownership

Which process owns each piece of state and configuration.

## Communication

IPC, D-Bus and Wayland protocols between components.

## Session lifecycle

Login, startup, logout, shutdown.

## Failure behavior

What happens when each process crashes or restarts.

## Decisions

- The compositor owns hot corners and hot edges. It sees pointer input directly, and they keep working without the shell.
- The compositor owns the overview. Umbriel has the most complete one, and Umbriel must stay usable without the shell.
- Settings is a separate application, not part of the shell process.
- The lock screen runs in the greeter process, merged with the display manager. Login and unlock are the same screen, so they share one implementation.
