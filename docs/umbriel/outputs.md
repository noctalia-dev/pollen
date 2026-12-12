---
program: Umbriel
section: Configuration
order: 80
icon: monitor
---

# Displays

Umbriel calls each monitor an output. Set its resolution, refresh rate, position, and scale independently.

## Find your displays

Inside an Umbriel session, list the connected outputs and the modes each one supports.

```sh
umbriel outputs
```

Use a connector name such as `DP-1` when you want settings to apply to anything plugged into that port. Use the reported **Config name** if the settings should follow a particular monitor between ports.

## Set scale and position

In your [configuration file](configuration.md), replace the connector and mode below with values from the list. This example places the monitor at the origin and scales the desktop to 125 percent.

```toml
[output.DP-1]
mode = "3840x2160@165"
position = [0, 0]
scale = 1.25
```

Position uses logical coordinates. A display 3840 pixels wide at this scale occupies 3072 logical pixels, so a monitor immediately to its right starts at `[3072, 0]`.

## Disconnect a monitor

Umbriel moves populated workspaces to another active monitor. Reconnect the original output and those workspaces return. A window that you moved out of a temporary workspace stays where you put it.
