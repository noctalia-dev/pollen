---
section: Umbriel reference
config: umbriel
order: 4
icon: monitor
label: Displays
---

# Displays and scaling

Give each screen its own table. Use the connector or monitor name for `<name>`, for example `[output.DP-1]`. For brightness and Night Light, see [Pollen’s display controls](devices.md#brightness).

## `[output.<name>]`

This example places a screen at the upper left and makes everything on it 25% larger.

```toml
[output.DP-1]
position = [0, 0]
scale = 1.25
```

| Key | What it controls |
| --- | --- |
| `bit_depth` | Use `8` or `10` bits per channel for SDR. |
| `color_profile` | Choose `none`, `edid` or the path to an ICC profile. |
| `cyclic_workspaces` | Wrap a workspace step around the ends of the inventory. |
| `direct_scanout` | Allow eligible fullscreen buffers to bypass composition. |
| `enabled` | Turn the monitor on or off. |
| `focus_at_startup` | Move the mouse cursor to this monitor on startup. |
| `hdr` | HDR activation policy. |
| `layout.mode` | Use `stacking`, `scrolling`, `dwindle` or `master` on this display. |
| `layout.scrolling.default_extent_fraction` | Initial scrolling-column extent on this output, 0.1 to 4.0. |
| `min_workspaces` | Minimum count for a dynamic output. |
| `mode` | Resolution and optional refresh rate, such as `"2560x1440@165"`, or a mode keyword. |
| `position` | Top-left position in logical coordinates. |
| `scale` | Output scale from 0.25 to 4.0. |
| `screen_cast_effect` | Replace `effects.screen_cast` with a screen preset or pool, or `"off"` to disable it on this output. |
| `screen_effect` | Replace `effects.screen` with a screen preset or pool, or `"off"` to disable it on this output. |
| `sdr_gamut` | Choose `native` or `srgb` when a display profile is active. |
| `sdr_transfer` | Apply the `gamma22` or `srgb` curve to untagged SDR content on an HDR display. |
| `sdr_white` | SDR reference white in cd/m² while HDR is active, from 80 to 1000. |
| `tearing` | Allow eligible fullscreen windows to use asynchronous page flips. |
| `transform` | Rotation or reflection. |
| `vrr` | Variable refresh rate. Choose `disabled`, `always` or `fullscreen`. |
| `workspace_axis` | Workspace arrangement axis. |
| `workspaces` | A fixed count, a list of workspace names or `"dynamic"`. |

## Arrange workspaces

Set `workspaces` to `"dynamic"` to grow the list as you go, a number to keep a fixed count, or a list of names. See [workspace rules](workspaces.md#workspace) to set different layouts for named workspaces.

## Games and video

For a monitor with a variable refresh rate, check `vrr`. For high dynamic range, check `hdr` and `sdr_white`. The available modes depend on the display and graphics hardware.

## Stream a virtual display

A virtual display has its own windows and workspaces, so you can share it separately. For example, run `umbriel output-create stream 1920x1080@60` in a terminal to create one called **stream**.

To open an app there, use a [window rule](rules.md#windowrule) with `default_output = "stream"`. For a streaming app that creates its own display, use the name it assigns instead. Run `umbriel output-destroy stream` when you’ve finished with the display you created.
