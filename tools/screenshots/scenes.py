"""The guide screenshots, one function per group. run.py starts this file inside the sandbox."""

import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
from typing import NamedTuple

from PIL import Image, ImageChops, ImageDraw

HERE = Path(__file__).resolve().parent
OUTPUT = "HEADLESS-1"
CORNER = 12
UMBRIEL = "umbriel/umbriel"
PICKER = "portal/umbriel-share-picker"
# Its folders take the palette's accent color; those of Adwaita, the fallback, are always blue.
ICON_THEME = "breeze-dark"
UMBRIEL_CONFIG = """
[general]
show_cheatsheet = false
[layout]
mode = "stacking"
[hot_corners.top_left]
enabled = false
[overview.switcher]
style = "icons"
"""
# shot(crop=True) cuts the window out and rounds it itself.
BARE_WINDOWS = """
[appearance]
border_width = 0
corner_radius = 0
[appearance.shadow]
enabled = false
"""
TEXTS = {
    "session.txt": "$ ls\nDesktop    Downloads  Pictures  Reports\nDocuments  Music      Projects  Videos\n$ \n",
    "notes.txt": "Weekend\n\n- Water the plants\n- Return the library books\n- Call Sam about the trip\n",
    "Documents/notes.txt": "Notes\n",
    "Documents/budget.csv": "month,total\nJanuary,1200\n",
    "Documents/Notes/groceries.txt": "Groceries\n\n- Bread\n- Apples\n",
    "Documents/Notes/meeting.txt": "Meeting on Tuesday\n",
    "Documents/Notes/packing.txt": "Passport\nCharger\n",
    "Projects/ideas.txt": "Ideas\n",
    "Projects/schedule.csv": "day,task\nMonday,Plan\n",
    "Music/credits.txt": "Credits\n",
    "Music/setlist.csv": "track,title\n1,Opening\n",
}
FOLDERS = (
    "Desktop",
    "Downloads",
    "Videos",
    "Reports",
    "Pictures/Holidays",
    "Projects/website",
    "Projects/notes",
    "Music/Albums",
    "Music/Concerts",
    "Music/Playlists",
)


def differs(old, new):
    """Whether more than a blinking caret changed."""
    changed = ImageChops.difference(old, new).convert("L").point(lambda value: 255 if value > 8 else 0)
    return changed.histogram()[255] > 200


FOOT_TEMPLATE = """font=monospace:size=11
pad=12x12
[colors-dark]
background={{ colors.terminal_background.default.hex_stripped }}
foreground={{ colors.terminal_foreground.default.hex_stripped }}
"""


class Session:
    def __init__(self, size, build, wallpapers):
        self.size, self.build, self.wallpapers = size, build, wallpapers
        self.umbriel = build / UMBRIEL
        self.home = Path(os.environ["HOME"])
        self.config = Path(os.environ["XDG_CONFIG_HOME"])
        self.pictures = self.home / "Pictures"

    def seed_home(self):
        for folder in FOLDERS:
            (self.home / folder).mkdir(parents=True)
        for name, text in TEXTS.items():
            path = self.home / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        for picture in (HERE / "pictures").glob("*.jpg"):
            shutil.copyfile(picture, self.pictures / picture.name)
        stamp = 1767323040  # 2026-01-02 03:04 UTC
        for path in [*self.home.rglob("*"), self.home]:
            os.utime(path, (stamp, stamp))
        kinds = {"DESKTOP": "Desktop", "DOCUMENTS": "Documents", "DOWNLOAD": "Downloads"}
        kinds |= {"MUSIC": "Music", "PICTURES": "Pictures", "VIDEOS": "Videos"}
        dirs = "".join(f'XDG_{kind}_DIR="$HOME/{folder}"\n' for kind, folder in kinds.items())
        (self.config / "user-dirs.dirs").write_text(dirs)
        (self.config / "gtk-3.0").mkdir()
        bookmarks = "".join(f"file://{self.home}/{name} {name}\n" for name in ("Projects", "Reports"))
        (self.config / "gtk-3.0/bookmarks").write_text(bookmarks)
        settings = self.config / "glib-2.0/settings/keyfile"
        settings.parent.mkdir(parents=True)
        settings.write_text(f"[org/gnome/desktop/interface]\nicon-theme='{ICON_THEME}'\n")

    def write_theme(self):
        """Give every program Pollen's default palette, which Pollen Desktop only does once a user enables it."""
        template = Path("foot.ini.in").resolve()
        template.write_text(FOOT_TEMPLATE)
        theme = [self.build / "desktop/pollen-theme", "--builtin", "Pollen", "--default-mode", "dark"]
        self.run(*theme, "--apply-templates", "--builtin-id", "luciole", "--builtin-id", "umbriel")
        self.run(*theme, "--render", f"{template}:{self.config / 'foot/foot.ini'}")

    def start(self, bare):
        self.seed_home()
        self.write_theme()
        config = Path("umbriel.toml").resolve()
        output = f'[output.{OUTPUT}]\nmode = "{self.size[0]}x{self.size[1]}"\nscale = 1.0\n'
        theme = f'"{self.config / "umbriel/pollen-theme.toml"}"'
        config.write_text(f"[include]\nfiles = [{theme}]\n" + UMBRIEL_CONFIG + output + (BARE_WINDOWS if bare else ""))
        overrides = Path(os.environ["XDG_STATE_HOME"]) / "pollen/umbriel.toml"
        overrides.parent.mkdir()
        self.spawn(self.umbriel, "-c", config, "--overrides", overrides)
        runtime = Path(os.environ["XDG_RUNTIME_DIR"])
        socket = self.until("Umbriel's socket", lambda: next(runtime.glob("umbriel-wayland-*.sock"), None))
        os.environ["UMBRIEL_SOCKET"] = str(socket)
        os.environ["WAYLAND_DISPLAY"] = socket.stem.removeprefix("umbriel-")
        self.until("the output", lambda: [output["name"] for output in self.query("outputs")] == [OUTPUT])
        # In the middle of the screen the pointer would highlight what is under it and open tooltips.
        self.run("wlrctl", "pointer", "move", "9999", "9999")

    def spawn(self, *command, **options):
        return subprocess.Popen([str(part) for part in command], **options)

    def run(self, *command):
        return subprocess.run([str(part) for part in command], check=True, stdout=subprocess.PIPE, timeout=15).stdout

    def until(self, what, ready, seconds=15):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            try:
                if result := ready():
                    return result
            except subprocess.CalledProcessError:
                pass  # the program is still starting; the deadline reports it
            time.sleep(0.1)
        raise RuntimeError(f"timed out waiting for {what}")

    def query(self, what):
        return json.loads(self.run(self.umbriel, what, "--json"))

    def msg(self, *args):
        self.run(self.umbriel, "msg", *args)

    def pollen(self, *args):
        return self.run(self.build / "desktop/pollen-msg", *args)

    def key(self, *args):
        # wtype brings its own keyboard: the app has to bind it, or the first key is lost.
        self.run("wtype", "-s", "300", "-d", "80", *args, "-s", "100")

    def ctrl(self, key):
        self.key("-M", "ctrl", "-k", key, "-m", "ctrl")

    def grab(self):
        return Image.open(io.BytesIO(self.run("grim", "-o", OUTPUT, "-"))).convert("RGB")

    def settle(self):
        """Wait until the screen has stopped changing for a second and return it."""
        previous, still = self.grab(), 0
        for _ in range(60):
            time.sleep(0.25)
            current = self.grab()
            still = 0 if differs(previous, current) else still + 1
            if still == 4:
                return current
            previous = current
        raise RuntimeError("the screen never stopped changing")

    def changes(self, action, *args):
        """Run an action that must visibly change the screen."""
        before = self.settle()
        action(*args)
        self.until(f"a visible change from {args}", lambda: differs(before, self.grab()))

    def shot(self, name, crop=False):
        try:
            image = self.settle()
        except RuntimeError as error:
            raise RuntimeError(f"{name}: {error}") from error
        if crop:
            (window,) = self.query("windows")
            x, y, width, height = (window[key] for key in "xywh")
            if x < 0 or y < 0 or x + width > self.size[0] or y + height > self.size[1]:
                raise RuntimeError(f"{name}: the window is not fully on screen")
            image = image.crop((x, y, x + width, y + height))
            # Drawn at four times the size for smooth corners.
            mask = Image.new("L", (width * 4, height * 4))
            ImageDraw.Draw(mask).rounded_rectangle((0, 0, width * 4 - 1, height * 4 - 1), CORNER * 4, 255)
            image.putalpha(mask.resize(image.size, Image.Resampling.LANCZOS))
        if all(low == high for low, high in image.convert("RGB").getextrema()):
            raise RuntimeError(f"{name}: blank screen")
        image.save(Path("shots") / name, lossless=True)
        print(f"captured {name}", flush=True)

    def open(self, *command):
        """Start a program and wait for its window."""
        count = len(self.query("windows"))
        app = self.spawn(*command)
        self.until(f"a window of {command[0]}", lambda: len(self.query("windows")) > count)
        self.settle()
        return app

    def close(self, *apps):
        for app in apps:
            app.terminate()
            app.wait(10)
        self.until("the windows to close", lambda: not self.query("windows"))

    def luciole(self, folder, *settings):
        """Open Luciole with only these [browser] settings."""
        config = self.config / "luciole"
        config.mkdir(exist_ok=True)
        (config / "settings.toml").unlink(missing_ok=True)  # saved by the previous instance
        (config / "config.toml").write_text("\n".join(("[browser]", *settings, "")))
        return self.open(self.build / "luciole/luciole", folder)

    def go(self, folder):
        """Open a folder in the current tab through the location bar."""
        self.settle()
        self.ctrl("l")
        self.key(str(folder))
        self.key("-k", "Return")
        self.settle()

    def terminal(self, title, file, size):
        return self.open("foot", "-T", title, "-W", size, "sh", "-c", f"cat '{self.home / file}'; exec cat")

    def desktop(self):
        """Start Pollen Desktop on the laptop that services.py makes up."""
        bus = Path(os.environ["XDG_RUNTIME_DIR"]) / "system_bus"
        self.spawn("dbus-daemon", "--session", "--nofork", f"--address=unix:path={bus}")
        self.until("the system bus", bus.exists)
        os.environ["DBUS_SYSTEM_BUS_ADDRESS"] = f"unix:path={bus}"
        services = self.spawn(sys.executable, "-B", HERE / "services.py", stdout=subprocess.PIPE)
        if services.stdout.readline() != b"ready\n":
            raise RuntimeError("services.py did not start")
        self.spawn(self.build / "desktop/pollen-desktop")
        self.until("Pollen Desktop", lambda: self.pollen("status"))
        self.wallpaper("dark")

    def wallpaper(self, mode):
        picture = self.wallpapers / f"2027/sculpted_drift_{mode}.webp"
        self.pollen("wallpaper-set", picture)
        self.until("the wallpaper", lambda: str(picture) in self.pollen("wallpaper-get").decode())
        self.settle()


def luciole(session):
    app = session.luciole(session.home, 'view_mode = "list"')
    session.shot("luciole-window.webp", crop=True)
    session.shot("luciole-places.webp", crop=True)
    session.changes(session.ctrl, "comma")
    session.shot("luciole-settings.webp", crop=True)
    session.close(app)

    app = session.luciole(session.pictures, 'view_mode = "grid"')
    session.key("-k", "Down", "-k", "Right")
    session.shot("luciole-view-grid.webp", crop=True)
    session.changes(session.ctrl, "2")
    session.shot("luciole-view-list.webp", crop=True)
    session.close(app)

    app = session.luciole(session.home, 'view_mode = "list"', "show_preview = false")
    session.changes(session.ctrl, "3")
    session.key("-k", "Down", "-k", "Down")  # Documents
    for _ in range(2):
        session.settle()  # each column loads before the next key
        session.key("-k", "Right")
    session.shot("luciole-view-columns.webp", crop=True)
    session.close(app)

    app = session.luciole(session.home / "Documents", 'view_mode = "list"', "show_preview = false")
    session.ctrl("t")
    session.go(session.home / "Projects")
    session.changes(session.key, "-k", "F3")
    session.go(session.pictures)
    session.ctrl("t")
    session.go(session.home / "Music")
    session.key("-k", "F6")
    session.shot("luciole-split-view.webp", crop=True)
    session.close(app)

    app = session.luciole(session.pictures, 'view_mode = "list"')
    session.key("-k", "Down", "-k", "Down")
    session.shot("luciole-preview.webp", crop=True)
    session.close(app)


def umbriel(session):
    def windows(shell, notes):
        return [
            session.luciole(session.pictures, 'view_mode = "grid"', "show_preview = false"),
            session.terminal("Shell", "session.txt", shell),
            session.terminal("Notes", "notes.txt", notes),
        ]

    session.desktop()
    session.run(session.umbriel, "config", "set", "appearance.title_bar.mode", '"forced"')
    apps = windows("54x14", "38x11")
    session.shot("layout-stacking.webp")
    # From an empty workspace the switcher opens over the wallpaper instead of blending into a dark window.
    apps.insert(2, session.open(session.build / "settings/pollen-settings"))
    session.msg("workspace-switch", "--index", "2")
    for _ in range(2):  # to the second window
        session.changes(session.msg, "window-switcher-cycle")
    session.shot("window-switcher-icons.png")
    session.msg("window-switcher-close")
    session.msg("workspace-switch", "--index", "1")
    session.close(*apps)
    session.run(session.umbriel, "config", "unset", "appearance.title_bar.mode")

    session.msg("workspace-set-layout", "scrolling")
    apps = windows("76x18", "54x14")
    session.msg("column-focus-first")
    session.msg("window-focus-right")
    session.msg("column-center")
    session.shot("layout-scrolling.webp")
    session.msg("window-focus-right")
    session.msg("window-consume-from-left")
    session.msg("column-toggle-tabbed")
    session.shot("tab-groups.webp")

    # A small window on a second workspace gives the overviews something to tell apart.
    session.msg("workspace-switch", "--index", "2")
    session.msg("spawn-floating", f"foot -T Shell -W 40x7 sh -c 'cat {session.home}/session.txt; exec cat'")
    session.until("the floating window", lambda: len(session.query("windows")) == len(apps) + 1)
    session.msg("window-move-to", "top_right", "56", "56")
    session.msg("workspace-switch", "--index", "1")
    session.changes(session.msg, "overview-open")
    session.shot("workspaces-overview.webp")
    session.changes(session.msg, "overview-close")
    session.changes(session.msg, "overview-open", "spread")
    session.shot("spread-overview.webp")


def desktop(session):
    session.desktop()
    session.changes(session.pollen, "panel-toggle", "control-center")
    session.shot("desktop-control-center.webp")


def settings(session):
    session.desktop()
    session.open(session.build / "settings/pollen-settings", "--page", "appearance")
    session.shot("settings-appearance.webp")


def portal(session):
    session.desktop()
    session.luciole(session.pictures, 'view_mode = "grid"', "show_preview = false")
    # What the portal sends when an app asks to share the screen.
    windows = [
        {"identifier": window["id"], "app_id": window["app_id"], "title": window["title"]}
        for window in session.query("windows")
    ]
    width, height = session.size
    output = {"name": OUTPUT, "title": "Desktop", "width": width, "height": height, "focused": True}
    request = {"types": ["monitor", "window"], "region": True, "outputs": [output], "windows": windows}

    def ask():
        picker = session.spawn(session.build / PICKER, stdin=subprocess.PIPE)
        picker.stdin.write(json.dumps(request).encode())
        picker.stdin.close()

    session.changes(ask)
    session.shot("portal-share-picker.webp")


def website(session):
    session.desktop()
    for mode in ("dark", "light"):
        session.pollen("theme-mode-set", mode)
        session.wallpaper(mode)
        session.changes(session.pollen, "panel-toggle", "control-center")
        session.shot(f"control-center-{mode}.webp")
        session.changes(session.pollen, "panel-toggle", "control-center")


class Group(NamedTuple):
    scene: object
    programs: tuple  # from the build folder
    folder: str = "docs/assets"
    size: tuple = (1280, 800)
    bare: bool = False


DESKTOP = ("desktop/pollen-desktop", "desktop/pollen-msg", "desktop/pollen-theme")
GROUPS = {
    "luciole": Group(luciole, ("luciole/luciole", "desktop/pollen-theme"), bare=True),
    "umbriel": Group(umbriel, (*DESKTOP, "luciole/luciole", "settings/pollen-settings")),
    "desktop": Group(desktop, DESKTOP),
    "settings": Group(settings, (*DESKTOP, "settings/pollen-settings")),
    "portal": Group(portal, (*DESKTOP, "luciole/luciole", PICKER)),
    "website": Group(website, DESKTOP, folder="website/static/images", size=(1280, 720)),
}

if __name__ == "__main__":
    name, *paths = sys.argv[1:]
    group = GROUPS[name]
    # The sandbox ends every process that is still running when this one exits.
    session = Session(group.size, *map(Path, paths))
    session.start(group.bare)
    group.scene(session)
