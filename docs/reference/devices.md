---
section: Pollen
config: pollen
order: 9
icon: book
label: Devices and services
---

# Devices, location and power

Device options depend on what the computer and connected displays support. For quick changes, use [Control Center](../controls.md).

## `[audio]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `application_volume_sinks` | string array | `[]` | Virtual audio outputs to show as a single application slider. |
| `colorize_icons` | bool | `false` | Tint app icons in the mixer. |
| `enable_notification_sounds` | bool | `true` | Play a sound for notifications. |
| `enable_overdrive` | bool | `false` | Allow volume above 100%, up to 150%. |
| `enable_power_sounds` | bool | `true` | Play a sound when power connects or disconnects. |
| `enable_screenshot_sounds` | bool | `true` | Play a sound when taking a screenshot. |
| `enable_sounds` | bool | `true` | Play desktop sounds. |
| `enable_volume_sounds` | bool | `true` | Play a sound when the output volume changes. |
| `sound_theme` | string | `"freedesktop"` | Name of the installed sound theme. |
| `spectrum_frame_rate` | int | `60` | Audio visualizer updates per second. |

## `[battery]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `warning_threshold` | int | `10` | Charge percentage for the first low battery warning. |

## `[battery.device.<path>]`

Quote the device path, for example `[battery.device."/org/freedesktop/UPower/devices/battery_BAT1"]`.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `warning_threshold` | int | `10` | Warning level for the device with this UPower path. |

## `[bluetooth]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `preferred_adapter` | string | `""` | Bluetooth address of the [preferred adapter](../bluetooth.md#use-another-adapter), for example `20:21:22:23:24:25`. Empty selects the first available adapter. |
| `connect_when_enabled` | bool | `false` | Connect each paired, trusted device that is not connected when Bluetooth turns on, at startup, and after resume. |
| `connection_notifications` | bool | `false` | Show a notification when a device connects or disconnects automatically. |

## `[brightness]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enable_ddcutil` | bool | `true` | Use DDC/CI controls for external screens. Requires `ddcutil`. |
| `enable_scheduled_brightness` | bool | `false` | Adjust brightness automatically by time of day. |
| `ignore_mmids` | string array | `[]` | Monitor IDs to skip when using ddcutil. |
| `minimum_brightness` | float | `0.0` | Lower limit for the brightness slider, from 0 to 1. |
| `scheduled_day_brightness` | float | `1.0` | Daytime brightness, from 0 to 1. |
| `scheduled_night_brightness` | float | `0.5` | Nighttime brightness, from 0 to 1. |
| `sync_all_monitors` | bool | `false` | Change all connected screens together. |

## `[brightness.monitor.<name>]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `backend` | enum |  | Choose the brightness control method for this screen. |
| `backlight_device` | string |  | Backlight device to use for this screen. |
| `scheduled_day_brightness` | float |  | Daytime brightness for this screen. |
| `scheduled_night_brightness` | float |  | Nighttime brightness for this screen. |

## `[location]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `address` | string | `""` | City or address to use when automatic location is off. |
| `auto_locate` | bool | `false` | Estimate location from your IP address. |
| `custom_schedule` | bool | `false` | Use chosen times in place of local sunrise and sunset. |
| `latitude` | float |  | Latitude to use without an address or automatic location. |
| `longitude` | float |  | Longitude to use without an address or automatic location. |
| `sunrise` | string | `""` | Start of the day in 24-hour time. |
| `sunset` | string | `""` | Start of the night in 24-hour time. |

## `[nightlight]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `enabled` | bool | `false` | Adjust screen color with the day and night schedule. |
| `force` | bool | `false` | Keep the night temperature all day. |
| `temperature_day` | int | `6500` | Daytime color temperature in kelvin, 4000 to 7500. |
| `temperature_night` | int | `4000` | Nighttime temperature in kelvin, 2000 to 6500. Must stay at least 100 below `temperature_day`. |

## `[weather]`

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `effects` | bool | `true` | Draw weather effects. |
| `enabled` | bool | `true` | Enable the forecast and weather controls. |
| `refresh_minutes` | int | `30` | Minutes between forecast updates. |
| `unit` | string | `"metric"` | Use `metric` or `imperial` units. |

## `[system.monitor]`

The activity threshold starts highlighting a value. The critical threshold marks it as urgent.

| Key | Type | Default | What it controls |
| --- | --- | --- | --- |
| `cpu_freq_activity_threshold` | float | `2.5` | CPU frequency activity threshold in GHz. |
| `cpu_freq_critical_threshold` | float | `4.5` | CPU frequency critical threshold in GHz. |
| `cpu_poll_seconds` | float | `2.0` | CPU usage %, frequency, temperature, and load average (`1` / `5` / `15` min). |
| `cpu_temp_activity_threshold` | float | `60.0` | CPU temperature activity threshold in °C. |
| `cpu_temp_critical_threshold` | float | `85.0` | CPU temperature critical threshold in °C. |
| `cpu_temp_sensor_path` | string | `""` | CPU temperature sensor file. |
| `cpu_usage_activity_threshold` | float | `50.0` | CPU usage activity threshold in %. |
| `cpu_usage_critical_threshold` | float | `90.0` | CPU usage critical threshold in %. |
| `disk_free_activity_threshold` | float | `80.0` | Disk free activity threshold in %. |
| `disk_free_critical_threshold` | float | `95.0` | Disk free critical threshold in %. |
| `disk_free_pct_activity_threshold` | float | `80.0` | Disk free % activity threshold in %. |
| `disk_free_pct_critical_threshold` | float | `95.0` | Disk free % critical threshold in %. |
| `disk_poll_seconds` | float | `10.0` | Disk used/free for paths used by bar `sysmon` widgets, plus swap usage % and used/total MB. |
| `disk_used_activity_threshold` | float | `80.0` | Disk used activity threshold in %. |
| `disk_used_critical_threshold` | float | `95.0` | Disk used critical threshold in %. |
| `disk_used_pct_activity_threshold` | float | `80.0` | Disk used % activity threshold in %. |
| `disk_used_pct_critical_threshold` | float | `95.0` | Disk used % critical threshold in %. |
| `enabled` | bool | `true` | Run background sampling. |
| `gpu_poll_seconds` | float | `5.0` | GPU temperature, usage %, and VRAM used/total. |
| `gpu_temp_activity_threshold` | float | `60.0` | GPU temperature activity threshold in °C. |
| `gpu_temp_critical_threshold` | float | `85.0` | GPU temperature critical threshold in °C. |
| `gpu_usage_activity_threshold` | float | `50.0` | GPU usage activity threshold in %. |
| `gpu_usage_critical_threshold` | float | `95.0` | GPU usage critical threshold in %. |
| `gpu_vram_activity_threshold` | float | `50.0` | GPU VRAM usage activity threshold in %. |
| `gpu_vram_critical_threshold` | float | `90.0` | GPU VRAM usage critical threshold in %. |
| `memory_poll_seconds` | float | `2.0` | RAM usage % and used/total MB. |
| `net_rx_activity_threshold` | float | `1.0` | Network download activity threshold in MB/s. |
| `net_rx_critical_threshold` | float | `50.0` | Network download critical threshold in MB/s. |
| `net_tx_activity_threshold` | float | `1.0` | Network upload activity threshold in MB/s. |
| `net_tx_critical_threshold` | float | `50.0` | Network upload critical threshold in MB/s. |
| `network_poll_seconds` | float | `3.0` | Network download and upload throughput. |
| `ram_pct_activity_threshold` | float | `60.0` | RAM usage (also `ram_used`) activity threshold in %. |
| `ram_pct_critical_threshold` | float | `90.0` | RAM usage (also `ram_used`) critical threshold in %. |
| `swap_pct_activity_threshold` | float | `20.0` | Swap usage activity threshold in %. |
| `swap_pct_critical_threshold` | float | `80.0` | Swap usage critical threshold in %. |
