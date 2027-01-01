---
section: Umbriel
config: umbriel
order: 4
icon: monitor
---

# Displays

Give each screen its own table. Use the connector or monitor name for `<name>`, for example `[output.DP-1]`. For brightness and Night Light, see [Pollen’s display controls](../pollen/devices.md#brightness).

## `[output.<name>]`

This example places a screen at the upper left and makes everything on it 25% larger.

```toml
[output.DP-1]
position = [0, 0]
scale = 1.25
```

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `bit_depth` | int | `8` | Use `8` or `10` bits per channel for SDR. |
| `color_profile` | string | `"none"` | Choose `none`, `edid` or the path to an ICC profile. |
| `cyclic_workspaces` | bool | `false` | Wrap a workspace step around the ends of the inventory. |
| `direct_scanout` | bool | `true` | Allow eligible fullscreen buffers to bypass composition. |
| `enabled` | bool | `true` | Turn the monitor on or off. |
| `focus_at_startup` | bool | `false` | Move the mouse cursor to this monitor on startup. |
| `hdr` | enum | `"off"` | When to use HDR: `off`, `on`, `auto` for HDR content or `fullscreen` for fullscreen windows. |
| `layout.mode` | enum |  | Use `stacking`, `scrolling`, `dwindle` or `master` on this display. |
| `layout.scrolling.default_extent_fraction` | float |  | Initial scrolling-column extent on this output, 0.1 to 4.0. |
| `layout.scrolling.underfull_strip_align` | enum |  | Align a strip narrower than this display `left`, `right`, `top`, `bottom` or `center`. |
| `min_workspaces` | int | `1` | Minimum count for a dynamic output. |
| `mode` | string |  | Resolution and optional refresh rate, such as `"2560x1440@165"`, or a mode keyword. |
| `position` | int array |  | Top-left position in logical coordinates. |
| `scale` | float |  | Output scale from 0.25 to 4.0. |
| `screen_cast_effect` | string |  | Replace `effects.screen_cast` with a screen preset or pool, or `"off"` to disable it on this output. |
| `screen_effect` | string |  | Replace `effects.screen` with a screen preset or pool, or `"off"` to disable it on this output. |
| `sdr_gamut` | enum | `"native"` | Choose `native` or `srgb` when a display profile is active. |
| `sdr_transfer` | enum | `"gamma22"` | Apply the `gamma22` or `srgb` curve to untagged SDR content on an HDR display. |
| `sdr_white` | float | `203.0` | SDR reference white in cd/m² while HDR is active, from 80 to 1000. |
| `tearing` | bool | `false` | Allow eligible fullscreen windows to use asynchronous page flips. |
| `transform` | enum |  | Rotate with `normal`, `90`, `180` or `270`, or mirror first with `flipped`, `flipped-90`, `flipped-180` or `flipped-270`. |
| `vrr` | enum | `"disabled"` | Variable refresh rate. Choose `disabled`, `always`, `fullscreen` or `fullscreen_any` to also count fullscreen windows on hidden workspaces. |
| `workspace_axis` | enum | `"vertical"` | Arrange workspaces along a `vertical` or `horizontal` axis. |
| `workspaces` | int or string array | `"dynamic"` | A fixed count, a list of workspace names, `"dynamic"` or `"global"` to give every workspace a name shared across displays. |

## Arrange workspaces

Set `workspaces` to `"dynamic"` to grow the list as you go, a number to keep a fixed count, or a list of names. See [workspace rules](workspaces.md#workspace) to set different layouts for named workspaces.

## Games and video

For a monitor with a variable refresh rate, check `vrr`. For high dynamic range, check `hdr` and `sdr_white`. The available modes depend on the display and graphics hardware.

## Stream a virtual display

A virtual display has its own windows and workspaces, so you can share it separately. For example, run `umbriel output-create stream 1920x1080@60` in a terminal to create one called **stream**.

To open an app there, use a [window rule](rules.md#windowrule) with `default_output = "stream"`. For a streaming app that creates its own display, use the name it assigns instead. Run `umbriel output-destroy stream` when you’ve finished with the display you created.
