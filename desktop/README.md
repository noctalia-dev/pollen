# Desktop

Bar, launcher, notifications and the rest of the desktop UI (`pollen-desktop`), plus the run-once theme and template generator (`pollen-theme`). Serves [pollen-desktop-ipc](../protocols/pollen-desktop-ipc/) directly from `ConfigService`. See [ARCHITECTURE.md](../ARCHITECTURE.md).

## Running locally

From `desktop/`, enter `nix develop` and use `just run` for a debug build or
`just run release` for an optimized build. From the repository root, use
`just run desktop` or `just run desktop release`. The desktop-only shell is
available with `nix develop .#pollen-desktop` from the root.
