# AI guidance

The project rules live in versioned files. Read them before changing anything; they are binding:

- [SCOPE.md](SCOPE.md): what Pollen is, for whom, and what it is not.
- [ARCHITECTURE.md](ARCHITECTURE.md): processes, ownership, communication, packages.
- [CONTRIBUTING.md](CONTRIBUTING.md): build, branches, commits, contribution rules, code structure.

## Assistant-only rules

- Never settle an open design question by guessing. Ask the maintainers; until it is answered it belongs in an issue, not in the docs.
- Leave `ARCHITECTURE.md` alone unless the change meets the architecture rule in [CONTRIBUTING.md](CONTRIBUTING.md#contribution-rules). If the existing decision still holds, do not append how the code implements it.
- When documentation is needed, update the document that already covers the topic. Start a new document only for a new topic.
- Pollen grows out of `noctalia-dev/umbriel`, `noctalia-dev/noctalia`, `noctalia-dev/noctalia-greeter`, `noctalia-dev/luciole` and `noctalia-dev/xdg-desktop-portal-umbriel`. Read them for research, from a local checkout if the user has one, and quote facts with file paths. They are input, not specification; do not document how they used to work.
- Test anything that needs a compositor, the GPU or input devices in a nested Umbriel session built from this tree. The user's own session stays untouched: no restarting it, and no killing processes by name.
- Give isolated runs their own `XDG_RUNTIME_DIR` and throwaway `XDG_CONFIG_HOME`, `XDG_CACHE_HOME`, `XDG_DATA_HOME` and `XDG_STATE_HOME`. Run comparison apps under `dbus-run-session` so they cannot reach the user's running instances. Run Umbriel itself under `dbus-run-session` too: without `WAYLAND_DISPLAY`, `WAYLAND_SOCKET` or `DISPLAY` it acts as a native session, and can overwrite graphical variables in the inherited bus's activation environment and blank them on clean exit.
- Run `clang-format -i` on C++ files you edit before finishing. `just format-check` takes no file arguments and checks the whole tree.
- Report the verification you performed and why it fits the change. A change is not incomplete merely because it adds no unit test.
