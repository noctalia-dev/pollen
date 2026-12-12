---
program: Umbriel
section: Configuration
order: 70
icon: settings
---

# Configuration file

Umbriel reads its settings from a TOML file. Most changes take effect as soon as you save the file.

## Locate the file

Umbriel looks in your user configuration directory first, then in the system configuration directories, then in the packaged defaults. The usual user path is `~/.config/umbriel/config.toml`.

If you have no user file yet, start with a copy of the packaged file. The `-n` option leaves an existing copy alone.

```sh
mkdir -p ~/.config/umbriel
cp -n /usr/share/umbriel/config.toml ~/.config/umbriel/config.toml
```

For a manual install under `/usr/local`, look in `/usr/local/share/umbriel/` instead.

## Make a change

Open the file in a text editor. Find the `[layout]` section and set `gap` to `12` to put twelve logical pixels between tiled windows. Save and compare two windows side by side.

## Check for errors

If Umbriel rejects the change, your previous settings stay active. Run the validator to find the file, line, and column of each problem, even outside a running session.

```sh
umbriel config validate
```

Fix the reported problem and save again. Umbriel retries the reload automatically.

## Split settings across files

Move related settings into separate files in the same directory and include them in order.

```toml
[include]
files = ["appearance.toml", "keybinds.toml"]
```

The main file loads last. If you set a value there as well as in an included file, the main file takes precedence.
