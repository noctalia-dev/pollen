---
section: Reference
order: 9
icon: book
label: Devices and services
---

# Devices, location and power

Device options depend on what the computer and connected displays support. For quick changes, use [Control Center](../controls.md).

## `[audio]`

| Key | What it controls |
| --- | --- |
| `application_volume_sinks` | Virtual audio outputs to show as a single application slider. |
| `colorize_icons` | Tint app icons in the mixer. |
| `enable_notification_sounds` | Play a sound for notifications. |
| `enable_overdrive` | Allow volume above 100%, up to 150%. |
| `enable_power_sounds` | Play a sound when power connects or disconnects. |
| `enable_screenshot_sounds` | Play a sound when taking a screenshot. |
| `enable_sounds` | Play desktop sounds. |
| `enable_volume_sounds` | Play a sound when the output volume changes. |
| `sound_theme` | Name of the installed sound theme. |
| `sound_volume` | Volume of desktop sounds, from 0 to 1. |
| `spectrum_frame_rate` | Audio visualizer updates per second. |

## `[battery]`

| Key | What it controls |
| --- | --- |
| `warning_threshold` | Charge percentage for the first low battery warning. |

## `[battery.device.<path>]`

Quote the device path, for example `[battery.device."/org/freedesktop/UPower/devices/battery_BAT1"]`.

| Key | What it controls |
| --- | --- |
| `warning_threshold` | Warning level for the device with this UPower path. |

## `[bluetooth]`

| Key | What it controls |
| --- | --- |
| `connect_when_enabled` | Connect each paired, trusted device that is not connected when Bluetooth turns on, at startup, and after resume. |
| `connection_notifications` | Show a notification when a device connects or disconnects without you acting on it in Noctalia. |

## `[brightness]`

| Key | What it controls |
| --- | --- |
| `enable_ddcutil` | Use DDC/CI controls for external screens. |
| `enable_scheduled_brightness` | Adjust brightness automatically by time of day. |
| `ignore_mmids` | Monitor IDs to skip when using ddcutil. |
| `minimum_brightness` | Lower limit for the brightness slider, from 0 to 1. |
| `scheduled_day_brightness` | Daytime brightness, from 0 to 1. |
| `scheduled_night_brightness` | Nighttime brightness, from 0 to 1. |
| `sync_all_monitors` | Change all connected screens together. |

## `[brightness.monitor.<name>]`

| Key | What it controls |
| --- | --- |
| `backend` | Choose the brightness control method for this screen. |
| `backlight_device` | Backlight device to use for this screen. |
| `scheduled_day_brightness` | Daytime brightness for this screen. |
| `scheduled_night_brightness` | Nighttime brightness for this screen. |

## `[location]`

| Key | What it controls |
| --- | --- |
| `address` | City or address to use when automatic location is off. |
| `auto_locate` | Estimate location from your IP address. |
| `custom_schedule` | Use chosen times in place of local sunrise and sunset. |
| `latitude` | Latitude to use without an address or automatic location. |
| `longitude` | Longitude to use without an address or automatic location. |
| `sunrise` | Start of the day in 24-hour time. |
| `sunset` | Start of the night in 24-hour time. |

## `[nightlight]`

| Key | What it controls |
| --- | --- |
| `enabled` | Adjust screen color with the day and night schedule. |
| `force` | Keep the night temperature all day. |
| `temperature_day` | Daytime color temperature in kelvin. |
| `temperature_night` | Nighttime temperature in kelvin. |

## `[weather]`

| Key | What it controls |
| --- | --- |
| `effects` | Draw weather effects. |
| `enabled` | Enable the forecast and weather controls. |
| `refresh_minutes` | Minutes between forecast updates. |
| `unit` | Use `metric` or `imperial` units. |

## `[system.monitor]`

The activity threshold starts highlighting a value. The critical threshold marks it as urgent.

| Key | What it controls |
| --- | --- |
| `cpu_freq_activity_threshold` | CPU frequency activity threshold in GHz. |
| `cpu_freq_critical_threshold` | CPU frequency critical threshold in GHz. |
| `cpu_poll_seconds` | CPU usage %, frequency, temperature, and load average (`1` / `5` / `15` min). |
| `cpu_temp_activity_threshold` | CPU temperature activity threshold in °C. |
| `cpu_temp_critical_threshold` | CPU temperature critical threshold in °C. |
| `cpu_temp_sensor_path` | CPU temperature sensor file. |
| `cpu_usage_activity_threshold` | CPU usage activity threshold in %. |
| `cpu_usage_critical_threshold` | CPU usage critical threshold in %. |
| `disk_free_activity_threshold` | Disk free activity threshold in %. |
| `disk_free_critical_threshold` | Disk free critical threshold in %. |
| `disk_free_pct_activity_threshold` | Disk free % activity threshold in %. |
| `disk_free_pct_critical_threshold` | Disk free % critical threshold in %. |
| `disk_poll_seconds` | Disk used/free for paths used by bar `sysmon` widgets, plus swap usage % and used/total MB. |
| `disk_used_activity_threshold` | Disk used activity threshold in %. |
| `disk_used_critical_threshold` | Disk used critical threshold in %. |
| `disk_used_pct_activity_threshold` | Disk used % activity threshold in %. |
| `disk_used_pct_critical_threshold` | Disk used % critical threshold in %. |
| `enabled` | Run background sampling. |
| `gpu_poll_seconds` | GPU temperature, usage %, and VRAM used/total. |
| `gpu_temp_activity_threshold` | GPU temperature activity threshold in °C. |
| `gpu_temp_critical_threshold` | GPU temperature critical threshold in °C. |
| `gpu_usage_activity_threshold` | GPU usage activity threshold in %. |
| `gpu_usage_critical_threshold` | GPU usage critical threshold in %. |
| `gpu_vram_activity_threshold` | GPU VRAM usage activity threshold in %. |
| `gpu_vram_critical_threshold` | GPU VRAM usage critical threshold in %. |
| `memory_poll_seconds` | RAM usage % and used/total MB. |
| `net_rx_activity_threshold` | Network download activity threshold in MB/s. |
| `net_rx_critical_threshold` | Network download critical threshold in MB/s. |
| `net_tx_activity_threshold` | Network upload activity threshold in MB/s. |
| `net_tx_critical_threshold` | Network upload critical threshold in MB/s. |
| `network_poll_seconds` | Network download and upload throughput. |
| `ram_pct_activity_threshold` | RAM usage (also `ram_used`) activity threshold in %. |
| `ram_pct_critical_threshold` | RAM usage (also `ram_used`) critical threshold in %. |
| `swap_pct_activity_threshold` | Swap usage activity threshold in %. |
| `swap_pct_critical_threshold` | Swap usage critical threshold in %. |
