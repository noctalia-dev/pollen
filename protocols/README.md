# Protocols

Protocols shared by more than one component, used only at build time. A protocol used by one component lives in that component.

- `wayland/`: Wayland protocol XML files shared by more than one component.
- `ipc/`: the socket transport behind both control socket clients, plus shared D-Bus names for accounts and authorization errors.
- `umbriel-ipc/`: Umbriel's control socket client (`pollen::umbriel::ipc`).
- `pollen-desktop-ipc/`: `pollen-desktop`'s control socket client (`pollen::desktop::ipc`). Command names are declared in `commands.h`.
- `shell-completion/`: bash, zsh and fish scripts for every program that answers `complete`. Add a program in its `meson.build`.

## Shell completion

The scripts run `PROGRAM complete -- WORD...` with the words before the cursor. The last word is the one being completed and may be empty. The program decides what fits there:

- Exit 0: print one `value` or `value<TAB>description` per line. Each value replaces the whole word, including any `--flag=`. No space follows a value ending in `:`, so it can be continued. Bash's `menu-complete` is the exception: it adds the space when the list also holds values that do not end in `:`.
- Exit 2: the shell completes a path. It also offers any values printed.
- Exit 3: the shell completes a command name.
- Any other status: no candidates.
