"""Select independent CI jobs from a Git diff or a release tag."""
import json
import os
import re
import subprocess

SCHEMA_COMPONENTS = {"desktop", "settings"}
UMBRIEL_CLIENTS = SCHEMA_COMPONENTS | {"pinentry", "portal"}
CPP_COMPONENTS = UMBRIEL_CLIENTS | {"toolkit", "greeter", "luciole", "calculator", "umbriel"}
COMPONENTS = CPP_COMPONENTS | {"session"}
APPS = COMPONENTS - {"toolkit"}
BUILD_FILES = {"meson.build", "meson.options", "justfile", "VERSION", "third_party/meson.build"}
NIX_FILES = {"flake.nix", "flake.lock", ".github/workflows/packaging.yml"}
PACKAGE_NAMES = {name: f"pollen-{name}" for name in COMPONENTS}
PACKAGE_NAMES.update(
    calculator="pollen-calc", luciole="luciole", pinentry="pinentry-pollen",
    portal="xdg-desktop-portal-umbriel", umbriel="umbriel",
)
NIX_RECIPES = {f"packaging/nix/{package}.nix": name for name, package in PACKAGE_NAMES.items()}
LINT_FILES = {
    ".clang-format", ".clang-tidy", ".github/workflows/lint.yml",
    ".github/scripts/lint.py", ".github/scripts/install-arch-deps.sh",
}
# The schema client is built only when both applications are enabled.
SCHEMA_INPUTS = (
    "desktop/config/", "desktop/ipc/", "desktop/tests/ipc_config_test.cpp",
    "settings/src/backends/desktop/", "settings/src/catalog/", "settings/src/model/",
    "settings/tests/desktop_live_test.cpp",
)


def changed_files(base):
    # Include deletions and both sides of moves between components.
    data = subprocess.check_output(["git", "diff", "--no-renames", "--name-only", "-z", base, "HEAD"])
    return [os.fsdecode(name) for name in data.split(b"\0") if name]


def release_scope(tag):
    match = re.fullmatch(r"(?:(\w+)/)?v\d+\.\d+\.\d+(?:[-+][\w.+-]+)?", tag)
    if not match or (match[1] and match[1] not in COMPONENTS):
        raise ValueError(f"Unknown release tag {tag!r}")
    if not match[1]:
        return COMPONENTS
    return {match[1], "toolkit"} if match[1] in CPP_COMPONENTS else {match[1]}


def plan(paths, *, full=False, tag=""):
    """Build and test the same components for a pull request or a push."""
    tests, packages = set(), set()
    website = integration = lint = False
    if tag or full:
        tests = release_scope(tag) if tag else COMPONENTS
        packages = tests
        website = integration = tests == COMPONENTS
        lint = bool(tests & CPP_COMPONENTS)
    else:
        for path in paths:
            root = path.partition("/")[0]
            if root in {"docs", "website", "brand"} or path == ".github/workflows/website.yml":
                website = True
            if path == "docs/reference/umbriel/actions.md":
                tests.add("umbriel")
            if path.endswith(".md"):
                continue
            if path in NIX_FILES or path in NIX_RECIPES:
                component = NIX_RECIPES.get(path)
                packages.update({component} if component in APPS else COMPONENTS)
            if path in BUILD_FILES or path == ".github/workflows/native.yml":
                tests.update(COMPONENTS)
            elif path.startswith("protocols/umbriel-ipc/"):
                tests.update(UMBRIEL_CLIENTS)
            elif root in {"toolkit", "protocols", "tests"} or path.startswith("third_party/wuffs/"):
                tests.update(COMPONENTS)
            elif path.startswith("third_party/luau/"):
                tests.add("desktop")
            elif root == "brand":
                tests.update({"settings", "greeter", "luciole"})
            elif root in APPS:
                tests.add(root)
            if path.startswith("umbriel/src/"):
                tests.add("settings")
            if path.startswith(SCHEMA_INPUTS):
                integration = True
            if path in LINT_FILES:
                lint = True
        integration |= SCHEMA_COMPONENTS <= tests
        lint |= bool(tests & CPP_COMPONENTS)

    builds = tests | {"desktop"} if integration else tests
    native = []
    for component in sorted(builds):
        suite = component if component in tests else "integration"
        combined = integration and component == "desktop"
        native.append({
            "component": component, "package": PACKAGE_NAMES[component], "suite": suite, "combined": combined,
        })
    workflows = full or (bool(tag) and tests == COMPONENTS) or any(path.startswith(".github/") for path in paths)
    return {
        "native": native,
        "packaging": bool(packages) or any(
            path.startswith("packaging/nix/") and path.endswith(".nix") for path in paths
        ),
        "packages": sorted(PACKAGE_NAMES[name] for name in packages),
        "website": website,
        "lint": lint,
        "workflows": workflows,
    }


def selection():
    event = os.environ["GITHUB_EVENT_NAME"]
    if os.environ.get("GITHUB_REF_TYPE") == "tag":
        return plan([], tag=os.environ["GITHUB_REF_NAME"]), None
    if event in {"schedule", "workflow_dispatch"}:
        return plan([], full=True), None
    # For PRs, compare GitHub's test merge or the merged squash to its first parent.
    base = "HEAD^1" if event == "pull_request" else os.environ["BEFORE"]
    if not base.strip("0") or subprocess.run(["git", "cat-file", "-e", base], stderr=subprocess.DEVNULL).returncode:
        # A new or force-pushed branch may have no reachable previous tip.
        return plan([], full=True), None
    paths = changed_files(base)
    return plan(paths), paths


if __name__ == "__main__":
    jobs, _ = selection()
    for key, value in jobs.items():
        print(f"{key}={json.dumps(value, separators=(',', ':'))}")
