#!/usr/bin/env python3
"""Regenerate the screenshots of the guide and of the website's home page.

    just screenshots [--out DIR] [GROUP ...]

Each group is a function in scenes.py. To add a screenshot, call session.shot("name.webp") in one of them and reference
assets/name.webp from a docs page. Nothing is written unless every requested group succeeds.
services.py makes up the hardware, music and weather that the desktop shows.

Every group runs in a headless Umbriel inside a sandbox with its own home, session bus and processes. Build Pollen,
Umbriel and the share picker in release mode first; installed copies are never used, and a debug build of Pollen shows an
extra icon in the bar.
Needs bwrap, dbus-run-session, dbus-daemon, grim, wtype, wlrctl, foot, PipeWire, WirePlumber, dbus-python, PyGObject and
Pillow with WebP.
"""

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from PIL import Image

import scenes

ROOT = Path(__file__).resolve().parents[2]
SCRATCH = Path("/mnt/ui")
HOME = "/home/talia"
TOOLS = ("bwrap", "dbus-run-session", "dbus-daemon", "grim", "wtype", "wlrctl", "foot", "pipewire", "wireplumber", "wpctl")


def capture(args, group, out):
    """Run one group in the sandbox and return its images."""
    env = {
        "PATH": f"{args.build}/toolkit:{args.build}/desktop:/usr/local/bin:/usr/bin:/bin",
        "LANG": "C.UTF-8",
        "TZ": "UTC",
        "HOME": HOME,
        "DBUS_SYSTEM_BUS_ADDRESS": "unix:path=/nonexistent",
        "GVFS_DISABLE_FUSE": "1",
        "WLR_BACKENDS": "headless",
        "WLR_HEADLESS_OUTPUTS": "1",
        "WLR_LIBINPUT_NO_DEVICES": "1",
        "LIBGL_ALWAYS_SOFTWARE": "1",
        "POLLEN_TOOLKIT_ASSETS_DIR": str(ROOT / "toolkit/assets"),
        "POLLEN_DESKTOP_APP_ASSETS_DIR": str(ROOT / "desktop/assets"),
        "POLLEN_SETTINGS_APP_ASSETS_DIR": str(ROOT / "settings/assets"),
    }
    out.mkdir()
    for name in ("home", "shots"):
        (out / name).mkdir()
    for name in ("RUNTIME_DIR", "CONFIG_HOME", "CACHE_HOME", "DATA_HOME", "STATE_HOME"):
        (out / name).mkdir(mode=0o700)
        env[f"XDG_{name}"] = str(SCRATCH / name)
    # The desktop shows the account and host names.
    (out / "passwd").write_text(f"talia:x:{os.getuid()}:{os.getgid()}:Talia:{HOME}:/bin/sh\n")
    command = ["bwrap", "--die-with-parent", "--unshare-pid", "--unshare-net", "--unshare-uts", "--hostname", "pollen"]
    command += ["--ro-bind", "/", "/", "--ro-bind", out / "passwd", "/etc/passwd"]
    command += ["--dev", "/dev", "--dev-bind-try", "/dev/dri", "/dev/dri", "--proc", "/proc"]
    # Only a made-up screen backlight at 42 % instead of this computer's devices.
    backlight = out / "class/backlight/screen"
    backlight.mkdir(parents=True)
    for name, value in {"brightness": "42", "max_brightness": "100", "type": "raw"}.items():
        (backlight / name).write_text(f"{value}\n")
    command += ["--ro-bind", out / "class", "/sys/class"]
    for hidden in ("/home", "/root", "/run", "/tmp", "/mnt"):
        command += ["--tmpfs", hidden]
    # Uninstalled builds read their assets from the source trees.
    for tree in sorted({ROOT, args.build, args.umbriel.parents[1], args.picker.parents[1], args.wallpapers}):
        if tree.exists():
            command += ["--ro-bind", tree, tree]
    command += ["--bind", out, SCRATCH, "--bind", out / "home", HOME, "--chdir", SCRATCH, "dbus-run-session", "--"]
    command += [sys.executable, "-B", ROOT / "tools/screenshots/scenes.py", group]
    command += [args.build, args.umbriel, args.picker, args.wallpapers]
    log = out / "log"
    with log.open("wb") as output:
        try:
            subprocess.run(command, env=env, stdout=output, stderr=output, timeout=180, check=True)
        except subprocess.SubprocessError as error:
            output.flush()
            tail = "\n".join(log.read_text(errors="replace").splitlines()[-40:])
            reason = "timed out" if isinstance(error, subprocess.TimeoutExpired) else "failed"
            raise RuntimeError(f"{tail}\n{group}: {reason}, nothing was written") from error
    return sorted((out / "shots").iterdir())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", default="build-release", help="Pollen build folder (default: %(default)s)")
    parser.add_argument("--umbriel", default="../umbriel/build-release/umbriel", help="default: %(default)s")
    parser.add_argument(
        "--picker",
        default="../xdg-desktop-portal-umbriel/build-release/umbriel-share-picker",
        help="default: %(default)s",
    )
    parser.add_argument("--wallpapers", default="../pollen-wallpapers", help="default: %(default)s")
    parser.add_argument("--out", help="put every image here instead of where the docs and website use it")
    parser.add_argument("groups", nargs="*", metavar="GROUP", help=f"{', '.join(scenes.GROUPS)}; default: all")
    args = parser.parse_args()
    if unknown := set(args.groups) - set(scenes.GROUPS):
        parser.error(f"unknown groups: {', '.join(sorted(unknown))}")
    groups = list(dict.fromkeys(args.groups)) or list(scenes.GROUPS)
    for name in ("build", "umbriel", "picker", "wallpapers"):
        setattr(args, name, (ROOT / getattr(args, name)).resolve())

    needed = {args.umbriel}
    for group in groups:
        needed |= {args.build / program for program in scenes.GROUPS[group].programs}
    if "portal" in groups:
        needed.add(args.picker)
    if missing := [str(path) for path in sorted(needed) if not (path.is_file() and os.access(path, os.X_OK))]:
        parser.error(f"build these first: {', '.join(missing)}")
    if set(groups) != {"luciole"} and not args.wallpapers.is_dir():
        parser.error(f"clone pollen-wallpapers first, or pass --wallpapers: {args.wallpapers}")
    if missing := [tool for tool in TOOLS if not shutil.which(tool)]:
        parser.error(f"install these first: {', '.join(missing)}")

    with tempfile.TemporaryDirectory(prefix="pollen-shots-") as scratch:
        shots = {}
        folders = {}
        for group in groups:
            folder = (ROOT / (args.out or scenes.GROUPS[group].folder)).resolve()
            print(f"Capturing {group}", flush=True)
            for path in capture(args, group, Path(scratch) / group):
                if path.name in shots:
                    raise RuntimeError(f"{path.name} is captured by two groups")
                shots[path.name] = path
                folders.setdefault(folder, []).append(path)
        if not args.groups:
            pages = "\n".join(page.read_text() for page in (ROOT / "docs").rglob("*.md"))
            if missing := set(re.findall(r"!\[[^\]]*\]\((?:\.\./)?assets/([^)\s]+)", pages)) - set(shots):
                raise RuntimeError(f"no scene captures these docs images: {', '.join(sorted(missing))}")
        for folder, paths in folders.items():
            folder.mkdir(parents=True, exist_ok=True)
            # Staged next to the target so each replacement is a rename.
            with tempfile.TemporaryDirectory(prefix=".shots-", dir=folder) as stage:
                for path in paths:
                    shutil.copyfile(path, Path(stage) / path.name)
                for path in paths:
                    os.replace(Path(stage) / path.name, folder / path.name)
            print(f"Wrote {len(paths)} screenshots to {folder}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError) as error:
        sys.exit(f"error: {error}")
