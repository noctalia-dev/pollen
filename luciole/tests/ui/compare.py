#!/usr/bin/env python3
"""Drive Luciole through scripted sessions, take screenshots, and compare two builds.

    compare.py NEW [--old OLD] [--out DIR] [SCENARIO ...]

NEW and OLD are luciole binaries, each in a build folder inside its own source tree. Without --old it only takes the
screenshots. Scenarios are the names in scenarios/; the default is all of them. Each run makes a new folder in DIR and
prints its name. There, <scenario>/sheet.png has every screenshot of NEW, and <scenario>/diff-<n>.png shows old and new
side by side for each one that differs.
A fading tooltip, a status line or the spinner of a running job can differ between two runs of one build: look at the
pictures, or run it again.

Each session runs in a headless Umbriel inside a sandbox: the system is read-only, and home, /tmp, the session bus and
the processes are private. There is no system bus, so no drive shows up, and Trash starts empty.

Needs umbriel, bwrap, dbus-run-session, grim, wtype, wayland-scanner, a C compiler and Pillow.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from PIL import Image, ImageChops

HERE = Path(__file__).resolve().parent
INSIDE = Path("/mnt/ui")
FAILURES = re.compile(r"assert|abort|terminate|segfault|core dump|runtime error|AddressSanitizer", re.IGNORECASE)


def build_pointer(out):
    """The compositor has no real mouse, so a small client provides one."""
    protocol = HERE.parents[2] / "protocols/wayland/wlr-virtual-pointer-unstable-v1.xml"
    subprocess.run(["wayland-scanner", "client-header", protocol, out / "virtual-pointer.h"], check=True)
    subprocess.run(["wayland-scanner", "private-code", protocol, out / "virtual-pointer.c"], check=True)
    sources = [HERE / "pointer.c", out / "virtual-pointer.c"]
    subprocess.run(["cc", "-I", out, *sources, "-o", out / "pointer", "-lwayland-client"], check=True)


def run(binary, scenario, out, pointer):
    out.mkdir(parents=True)
    shutil.copy(pointer, out / "pointer")
    shutil.copy(HERE / "session.sh", out)
    shutil.copy(HERE / "scenarios" / f"{scenario}.sh", out / "scenario.sh")
    # Uninstalled builds read their assets from the source tree.
    source = binary.parents[2]
    sandbox = ["bwrap", "--ro-bind", "/", "/", "--dev", "/dev", "--dev-bind", "/dev/dri", "/dev/dri"]
    sandbox += ["--proc", "/proc", "--tmpfs", "/mnt", "--tmpfs", "/tmp", "--ro-bind", source, source]
    sandbox += ["--bind", out, INSIDE, "--unshare-pid", "--die-with-parent"]
    with open(out / "output", "wb") as output:
        subprocess.run(
            [*sandbox, "bash", INSIDE / "session.sh", binary], stdout=output, stderr=output, check=False, timeout=300
        )
    return sorted(out.glob("shot-*.png"))


def sheet(images, path):
    width, height = images[0].size
    result = Image.new("RGB", (width * 2, height * ((len(images) + 1) // 2)))
    for index, image in enumerate(images):
        result.paste(image, (index % 2 * width, index // 2 * height))
    result.save(path)


def check(scenario, args, pointer):
    """Report lines, and whether the scenario ran cleanly without differences."""
    out = args.out / scenario
    builds = {"new": args.new} | ({"old": args.old} if args.old else {})
    with ThreadPoolExecutor() as pool:
        jobs = {name: pool.submit(run, binary, scenario, out / name, pointer) for name, binary in builds.items()}
        shots = {name: job.result() for name, job in jobs.items()}
    lines = []
    expected = len(re.findall(r"\bshot\b", (HERE / "scenarios" / f"{scenario}.sh").read_text()))
    for name, paths in shots.items():
        if len(paths) != expected:
            lines.append(f"{name}: {len(paths)} of {expected} screenshots, see {out / name}")
        text = (out / name / "log").read_text(errors="replace") + (out / name / "output").read_text(errors="replace")
        lines += [f"{name}: {line}" for line in text.splitlines() if FAILURES.search(line)]
    images = {name: [Image.open(path).convert("RGB") for path in paths] for name, paths in shots.items()}
    for name, found in images.items():
        if found and not found[0].getbbox():
            lines.append(f"{name}: no window appeared, see {out / name}")
    if images["new"]:
        sheet(images["new"], out / "sheet.png")
    for number, (old, new) in enumerate(zip(images.get("old", []), images["new"]), 1):
        area = ImageChops.difference(old, new).getbbox()
        # The compositor draws a pixel or two of the window corner differently from run to run.
        if area and (area[2] - area[0] > 2 or area[3] - area[1] > 2):
            lines.append(f"screenshot {number} differs in {area}")
            sheet([old, new], out / f"diff-{number:02}.png")
    if args.old and (out / "old/output").read_bytes() != (out / "new/output").read_bytes():
        lines.append(f"the printed output differs, see {out}/old/output and {out}/new/output")
    return lines, expected


def main():
    known = sorted(path.stem for path in (HERE / "scenarios").glob("*.sh"))
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("new", type=lambda path: Path(path).resolve(strict=True))
    parser.add_argument("scenarios", nargs="*", metavar="SCENARIO", help=", ".join(known))
    parser.add_argument("--old", type=lambda path: Path(path).resolve(strict=True))
    parser.add_argument("--out", type=lambda path: Path(path).resolve(), default=Path("/tmp/luciole-ui"))
    args = parser.parse_args()
    if unknown := set(args.scenarios) - set(known):
        parser.error(f"unknown scenarios: {', '.join(sorted(unknown))}")
    args.out.mkdir(parents=True, exist_ok=True)
    args.out = Path(tempfile.mkdtemp(prefix="run-", dir=args.out))
    print(f"Writing to {args.out}", flush=True)
    build_pointer(args.out)
    clean = True
    scenarios = list(dict.fromkeys(args.scenarios)) or known
    # The sessions mostly wait, but too many at once disturb each other's timing.
    with ThreadPoolExecutor(max_workers=4) as pool:
        results = pool.map(lambda scenario: check(scenario, args, args.out / "pointer"), scenarios)
        for scenario, (lines, expected) in zip(scenarios, results):
            clean = clean and not lines
            print(f"{scenario}: {'look at this' if lines else 'ok'} ({expected} screenshots)", flush=True)
            for line in lines:
                print(f"  {line}", flush=True)
    return 0 if clean else 1


if __name__ == "__main__":
    sys.exit(main())
