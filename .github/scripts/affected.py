"""Select independent CI jobs from a Git diff or a release tag."""
import json
import os
import re
import subprocess
from pathlib import Path

COMPONENTS = {"toolkit", "desktop", "settings"}
APPS = COMPONENTS - {"toolkit"}
BUILD_FILES = {"meson.build", "meson.options", "justfile", "VERSION", "third_party/meson.build"}
LINT_FILES = {
    ".clang-format", ".clang-tidy", ".github/workflows/lint.yml",
    ".github/scripts/lint.py", ".github/scripts/install-arch-deps.sh",
}
# The schema client is built only when both applications are enabled.
SCHEMA_INPUTS = (
    "desktop/config/", "desktop/ipc/", "desktop/tests/ipc_config_test.cpp",
    "settings/src/backends/desktop/", "settings/src/catalog/", "settings/src/model/",
    "settings/tests/desktop_schema_test.cpp",
)


def changed_files(base):
    # Include deletions and both sides of moves between components.
    data = subprocess.check_output(["git", "diff", "--no-renames", "--name-only", "-z", base, "HEAD"])
    return [os.fsdecode(name) for name in data.split(b"\0") if name]


def release_scope(tag):
    match = re.fullmatch(r"(?:(\w+)/)?v\d+\.\d+\.\d+(?:[-+][\w.+-]+)?", tag)
    if not match or (match[1] and match[1] not in COMPONENTS):
        raise ValueError(f"Unknown release tag {tag!r}")
    return {match[1], "toolkit"} if match[1] else COMPONENTS


def plan(paths, *, main=False, full=False, tag=""):
    """Build every component on main, but select suites from the whole push."""
    tests, packages = set(), set()
    website = integration = lint = False
    if tag or full:
        tests = release_scope(tag) if tag else COMPONENTS
        packages = tests
        website = integration = tests == COMPONENTS
        lint = True
    else:
        for path in paths:
            root = path.partition("/")[0]
            if root in {"docs", "website", "brand"} or path == ".github/workflows/website.yml":
                website = True
            if path.endswith(".md"):
                continue
            if path in {"flake.nix", "flake.lock", ".github/workflows/packaging.yml"} or root == "packaging":
                package = Path(path).stem.removeprefix("pollen-")
                packages.update({package} if package in APPS else COMPONENTS)
            if path in BUILD_FILES or path == ".github/workflows/native.yml":
                tests.update(COMPONENTS)
            elif path.startswith("protocols/umbriel-ipc/"):
                tests.update(APPS)
            elif root in {"toolkit", "protocols", "tests"} or path.startswith("third_party/wuffs/"):
                tests.update(COMPONENTS)
            elif path.startswith("third_party/luau/"):
                tests.add("desktop")
            elif root == "brand":
                tests.add("settings")
            elif root in APPS:
                tests.add(root)
            if path.startswith(SCHEMA_INPUTS):
                integration = True
            if path in LINT_FILES:
                lint = True
        integration |= APPS <= tests
        lint |= bool(tests)

    builds = set(COMPONENTS if main else tests)
    if integration:
        builds.add("desktop")
    native = []
    for component in sorted(builds):
        combined = integration and component == "desktop"
        suite = component if component in tests else ("integration" if combined else "")
        native.append({"component": component, "suite": suite, "combined": combined})
    workflows = full or (bool(tag) and tests == COMPONENTS) or any(path.startswith(".github/") for path in paths)
    return {"native": native, "packages": sorted(packages), "website": website, "lint": lint,
            "workflows": workflows}


def selection():
    event = os.environ["GITHUB_EVENT_NAME"]
    if os.environ.get("GITHUB_REF_TYPE") == "tag":
        return plan([], tag=os.environ["GITHUB_REF_NAME"]), None
    if event in {"schedule", "workflow_dispatch"}:
        return plan([], full=True), None
    base = "HEAD^1" if event == "pull_request" else os.environ["BEFORE"]
    if not base.strip("0") or subprocess.run(["git", "cat-file", "-e", base], stderr=subprocess.DEVNULL).returncode:
        # A new or force-pushed branch may have no reachable previous tip.
        return plan([], full=True), None
    paths = changed_files(base)
    return plan(paths, main=event == "push"), paths


if __name__ == "__main__":
    jobs, _ = selection()
    for key, value in jobs.items():
        print(f"{key}={json.dumps(value, separators=(',', ':'))}")
