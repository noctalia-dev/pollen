"""The laptop shown in the screenshots: Wi-Fi, Bluetooth, battery, sound, a playing song and the weather.

scenes.py runs this inside the sandbox, where both buses are private. It answers the reads Pollen Desktop makes, prints
"ready" and keeps running. Nothing here changes state: a click on a toggle has no effect.
"""

from datetime import datetime, timedelta, timezone
import json
import math
import os
from pathlib import Path
import subprocess
import time

import dbus
from dbus.mainloop.glib import DBusGMainLoop
import dbus.service
from gi.repository import GLib

NM = "org.freedesktop.NetworkManager"
NM_PATH = "/org/freedesktop/NetworkManager"
UPOWER = "org.freedesktop.UPower"
PROFILES = "org.freedesktop.UPower.PowerProfiles"
MPRIS = "org.mpris.MediaPlayer2"
ADAPTER = "/org/bluez/hci0"
BATTERY = "/org/freedesktop/UPower/devices/battery_BAT0"

# Name, signal strength, secured
NETWORKS = (("Lighthouse", 86, True), ("Harbor Café", 58, False), ("Studio 4", 47, True), ("Garden", 31, True))
# Name, icon, connected, battery
BLUETOOTH = (
    ("Headphones", "audio-headphones", True, 80),
    ("Mouse", "input-mouse", True, 65),
    ("Talia's Phone", "phone", False, None),
)
LOCATION = {"address": "Tokyo", "latitude": 35.6895, "longitude": 139.6917, "name": "Tokyo, Japan"}
BRIGHTNESS = "[brightness.monitor.HEADLESS-1]\nbacklight_device = \"screen\"\n"
PIPEWIRE = """
context.objects = [
  { factory = adapter args = {
    factory.name = support.null-audio-sink node.name = speakers node.description = "Speakers"
    media.class = Audio/Sink audio.position = [ FL FR ] object.linger = true
  } }
  { factory = adapter args = {
    factory.name = support.null-audio-sink node.name = microphone node.description = "Microphone"
    media.class = Audio/Source/Virtual audio.position = [ MONO ] object.linger = true
  } }
]
"""


class Fake(dbus.service.Object):
    """An object with fixed properties: {interface: {name: value}}."""

    def __init__(self, bus, path, properties):
        super().__init__(bus, path)
        self.properties = properties

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="ss", out_signature="v")
    def Get(self, interface, name):
        try:
            return self.properties[interface][name]
        except KeyError:
            raise dbus.exceptions.DBusException(
                f"no property {interface}.{name}", name="org.freedesktop.DBus.Error.UnknownProperty"
            ) from None

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        if interface not in self.properties:
            raise dbus.exceptions.DBusException(
                f"no interface {interface}", name="org.freedesktop.DBus.Error.UnknownInterface"
            )
        return self.properties[interface]


class Wifi(Fake):
    """NetworkManager, its settings and the Wi-Fi device share the method names Pollen calls."""

    @dbus.service.method(NM, out_signature="ao")
    def GetDevices(self):
        return [f"{NM_PATH}/Devices/1"]

    @dbus.service.method(f"{NM}.Settings", out_signature="ao")
    def ListConnections(self):
        return [f"{NM_PATH}/Settings/1"]

    @dbus.service.method(f"{NM}.Settings.Connection", out_signature="a{sa{sv}}")
    def GetSettings(self):
        name = NETWORKS[0][0]
        return {
            "connection": {"id": name, "type": "802-11-wireless", "uuid": "6f1c2a34-0000-4000-8000-000000000001"},
            "802-11-wireless": {"ssid": dbus.ByteArray(name.encode())},
        }

    @dbus.service.method(f"{NM}.Device.Wireless", out_signature="ao")
    def GetAccessPoints(self):
        return [f"{NM_PATH}/AccessPoint/{number}" for number in range(1, len(NETWORKS) + 1)]

    @dbus.service.method(f"{NM}.Device.Wireless", in_signature="a{sv}")
    def RequestScan(self, options):
        pass


class Bluez(dbus.service.Object):
    def __init__(self, bus, objects):
        super().__init__(bus, "/")
        self.objects = objects

    @dbus.service.method("org.freedesktop.DBus.ObjectManager", out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return self.objects


class Power(Fake):
    @dbus.service.method(UPOWER, out_signature="ao")
    def EnumerateDevices(self):
        return [BATTERY]

    @dbus.service.method(UPOWER, out_signature="o")
    def GetDisplayDevice(self):
        return BATTERY


def path(value):
    return dbus.ObjectPath(value)


def wifi(bus):
    active, device, ip = f"{NM_PATH}/ActiveConnection/1", f"{NM_PATH}/Devices/1", f"{NM_PATH}/IP4Config/1"
    points = [path(f"{NM_PATH}/AccessPoint/{number}") for number in range(1, len(NETWORKS) + 1)]
    objects = {
        NM_PATH: {
            NM: {
                "WirelessEnabled": True,
                "WirelessHardwareEnabled": True,
                "NetworkingEnabled": True,
                "State": dbus.UInt32(70),
                "Connectivity": dbus.UInt32(4),
                "ConnectivityCheckEnabled": False,
                "PrimaryConnection": path(active),
                "ActiveConnections": dbus.Array([path(active)], "o"),
            }
        },
        device: {
            f"{NM}.Device": {
                "Interface": "wlan0",
                "DeviceType": dbus.UInt32(2),
                "State": dbus.UInt32(100),
                "ActiveConnection": path(active),
                "Ip4Config": path(ip),
            },
            f"{NM}.Device.Wireless": {
                "Mode": dbus.UInt32(2),
                "ActiveAccessPoint": points[0],
                "AccessPoints": dbus.Array(points, "o"),
                "LastScan": dbus.Int64(time.monotonic() * 1000),
            },
        },
        active: {
            f"{NM}.Connection.Active": {
                "Id": NETWORKS[0][0],
                "Type": "802-11-wireless",
                "State": dbus.UInt32(2),
                "Connection": path(f"{NM_PATH}/Settings/1"),
                "Devices": dbus.Array([path(device)], "o"),
            }
        },
        ip: {
            f"{NM}.IP4Config": {
                "AddressData": dbus.Array([{"address": "192.168.1.20", "prefix": dbus.UInt32(24)}], "a{sv}")
            }
        },
        f"{NM_PATH}/Settings": {f"{NM}.Settings": {}},
        f"{NM_PATH}/Settings/1": {f"{NM}.Settings.Connection": {"Flags": dbus.UInt32(0), "Filename": ""}},
    }
    for point, (name, strength, secured) in zip(points, NETWORKS):
        objects[point] = {
            f"{NM}.AccessPoint": {
                "Ssid": dbus.ByteArray(name.encode()),
                "Strength": dbus.Byte(strength),
                "Frequency": dbus.UInt32(5180),
                "WpaFlags": dbus.UInt32(0),
                "RsnFlags": dbus.UInt32(0x188 if secured else 0),  # WPA2 with a password
            }
        }
    return [Wifi(bus, at, properties) for at, properties in objects.items()]


def bluetooth(bus):
    objects = {
        path(ADAPTER): {
            "org.bluez.Adapter1": {
                "Address": "00:00:5E:00:53:01",
                "Alias": "Pollen",
                "Powered": True,
                "Discoverable": False,
                "Pairable": True,
                "Discovering": False,
            }
        }
    }
    for number, (name, icon, connected, battery) in enumerate(BLUETOOTH, 2):
        interfaces = {
            "org.bluez.Device1": {
                "Adapter": path(ADAPTER),
                "Address": f"00:00:5E:00:53:{number:02}",
                "Alias": name,
                "Icon": icon,
                "Paired": True,
                "Trusted": False,  # Pollen would try to connect trusted devices
                "Connected": connected,
            }
        }
        if battery is not None:
            interfaces["org.bluez.Battery1"] = {"Percentage": dbus.Byte(battery)}
        objects[path(f"{ADAPTER}/dev_{number}")] = interfaces
    return [Bluez(bus, objects)]


def power(bus):
    battery = {
        "NativePath": "BAT0",
        "Type": dbus.UInt32(2),
        "PowerSupply": True,
        "IsPresent": True,
        "Percentage": 82.0,
        "State": dbus.UInt32(2),  # discharging
        "TimeToEmpty": dbus.Int64(5 * 3600 + 1200),
        "EnergyRate": 8.4,
        "Energy": 44.8,
        "EnergyFull": 54.6,
        "EnergyFullDesign": 57.0,
    }
    profiles = [{"Profile": name} for name in ("power-saver", "balanced", "performance")]
    active = {"ActiveProfile": "balanced", "PerformanceInhibited": "", "Profiles": dbus.Array(profiles, "a{sv}")}
    return [
        Power(bus, "/org/freedesktop/UPower", {UPOWER: {"OnBattery": True}}),
        Fake(bus, BATTERY, {f"{UPOWER}.Device": battery}),
        Fake(bus, "/org/freedesktop/UPower/PowerProfiles", {PROFILES: active}),
    ]


def music(bus, cover):
    metadata = {
        "mpris:trackid": path("/track/1"),
        "mpris:length": dbus.Int64(214_000_000),
        "mpris:artUrl": cover.as_uri(),
        "xesam:title": "Low Tide",
        "xesam:artist": dbus.Array(["Paper Lanterns"], "s"),
        "xesam:album": "Harbor Evenings",
    }
    player = {
        "PlaybackStatus": "Playing",
        "Rate": 1.0,
        "Volume": 1.0,
        "Position": dbus.Int64(83_000_000),
        "Metadata": dbus.Dictionary(metadata, "sv"),
    }
    player |= {f"Can{ability}": True for ability in ("Control", "Play", "Pause", "Seek", "GoNext", "GoPrevious")}
    return [Fake(bus, "/org/mpris/MediaPlayer2", {MPRIS: {"Identity": "Music"}, f"{MPRIS}.Player": player})]


def weather():
    """The forecast as Pollen Desktop caches it. It starts today, because the desktop drops days that are over."""
    zone = timezone(timedelta(hours=9))
    now = datetime.now(zone)
    codes = (2, 1, 61, 3, 0, 0, 2)
    hours = []
    for offset in range(7 * 24):
        hour = now.replace(minute=0) + timedelta(hours=offset)
        hours.append(
            {
                "time_iso": hour.strftime("%Y-%m-%dT%H:%M"),
                "weather_code": codes[offset // 24],
                "temperature_c": round(8 + 4 * math.sin((hour.hour - 9) * math.pi / 12), 1),
                "relative_humidity_percent": 54,
                "precipitation_probability_percent": 60 if codes[offset // 24] == 61 else 5,
                "is_day": 7 <= hour.hour < 17,
                "wind_speed_kmh": 11.0,
            }
        )
    days = []
    for offset, code in enumerate(codes):
        date = (now + timedelta(days=offset)).strftime("%Y-%m-%d")
        days.append(
            {
                "date_iso": date,
                "weather_code": code,
                "temperature_max_c": 12.0 - offset % 3,
                "temperature_min_c": 4.0 - offset % 2,
                "sunrise_iso": f"{date}T06:49",
                "sunset_iso": f"{date}T16:36",
            }
        )
    current = {"time_iso": now.strftime("%Y-%m-%dT%H:%M"), "temperature_c": 8.0, "apparent_temperature_c": 6.0}
    current |= {"weather_code": 2, "is_day": True, "wind_speed_kmh": 11.0, "relative_humidity_percent": 54}
    return {
        "valid": True,
        "location_name": LOCATION["name"],
        "latitude": LOCATION["latitude"],
        "longitude": LOCATION["longitude"],
        "utc_offset_seconds": 9 * 3600,
        "timezone": "Asia/Tokyo",
        "current": current,
        "forecast_hours": hours,
        "forecast_days": days,
        "fetched_at": int(time.time()),
    }


def write_files():
    config, cache = Path(os.environ["XDG_CONFIG_HOME"]), Path(os.environ["XDG_CACHE_HOME"]) / "pollen"
    devices = config / "pipewire/pipewire.conf.d/devices.conf"
    for folder in (config / "pollen", cache, devices.parent):
        folder.mkdir(parents=True, exist_ok=True)
    (config / "pollen/config.toml").write_text(f'[location]\naddress = "{LOCATION["address"]}"\n\n{BRIGHTNESS}')
    (cache / "location.json").write_text(json.dumps(LOCATION | {"auto_locate": False, "source_label": ""}))
    (cache / "weather.json").write_text(json.dumps({"snapshot": weather()}))
    devices.write_text(PIPEWIRE)


def start_sound():
    for program in ("pipewire", "wireplumber"):
        subprocess.Popen([program])
    for device, volume in (("@DEFAULT_AUDIO_SINK@", "0.65"), ("@DEFAULT_AUDIO_SOURCE@", "0.8")):
        for _ in range(100):
            if subprocess.run(["wpctl", "set-volume", device, volume], stderr=subprocess.DEVNULL).returncode == 0:
                break
            time.sleep(0.1)
        else:
            raise RuntimeError(f"PipeWire has no {device}")


if __name__ == "__main__":
    write_files()
    start_sound()
    DBusGMainLoop(set_as_default=True)
    system, session = dbus.SystemBus(), dbus.SessionBus()
    # Objects and names stay alive as long as something refers to them.
    kept = wifi(system) + bluetooth(system) + power(system)
    kept += music(session, Path(os.environ["HOME"]) / "Pictures/saint-ouen.jpg")
    kept += [dbus.service.BusName(name, system) for name in (NM, "org.bluez", UPOWER, PROFILES)]
    kept.append(dbus.service.BusName(f"{MPRIS}.music", session))
    print("ready", flush=True)
    GLib.MainLoop().run()
