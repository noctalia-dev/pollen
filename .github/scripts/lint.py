"""Check owned Markdown, and limit native checks to the affected translation units."""
import os
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

from affected import BUILD_FILES, COMPONENTS, CPP_COMPONENTS, LINT_FILES, UMBRIEL_CLIENTS, selection


def tracked():
    names = subprocess.check_output(["git", "ls-files", "-z"]).split(b"\0")
    return {os.fsdecode(name) for name in names if name and not name.startswith(b"third_party/")}


def prose_errors(text):
    fence = None
    for number, line in enumerate(text.splitlines(), 1):
        if line != line.rstrip():
            yield number, "trailing whitespace"
        marker = re.match(r"^\s*(`{3,}|~{3,})", line)
        if marker:
            if not fence:
                fence = marker[1]
            elif marker[1].startswith(fence):
                fence = None
        if not fence:
            prose = re.sub(r"`+[^`]*`+|<!--.*?-->", "", line)
            if "\u2014" in prose or re.search(r"\s--\s", prose):
                yield number, "avoid em dashes and double hyphens as sentence punctuation"
    if text and not text.endswith("\n"):
        yield len(text.splitlines()), "missing final newline"


def lint_prose(files):
    failed = False
    for path in sorted(files):
        if path.endswith(".md") and Path(path).is_file():
            for line, error in prose_errors(Path(path).read_text(encoding="utf-8")):
                print(f"{path}:{line}: {error}")
                failed = True
    return int(failed)


def tidy_targets(files, changed):
    # Include basenames can over-select, but catch transitive and relative includes.
    headers = {Path(path).name for path in changed if path.endswith(".h")}
    sources = {path for path in files & changed if path.endswith(".cpp")}
    if not headers:
        return sources
    users = defaultdict(set)
    for path in files:
        text = Path(path).read_text(encoding="utf-8")
        for include in re.findall(r'^\s*#\s*include\s*[<"]([^>"]+)', text, re.MULTILINE):
            users[Path(include).name].add(path)
    while headers:
        for path in users.pop(headers.pop(), ()):
            if path.endswith(".cpp"):
                sources.add(path)
            else:
                headers.add(Path(path).name)
    return sources


def lint_native(files, changed):
    sources = {path for path in files if path.endswith((".cpp", ".h"))}
    if changed is None or changed & (BUILD_FILES | LINT_FILES) or any(
        path.endswith(("/meson.build", ".xml")) or path.startswith("third_party/") for path in changed
    ):
        changed = sources
    if formatted := sorted(sources & changed):
        subprocess.run(["clang-format", "--dry-run", "-Werror", *formatted], check=True)
    if targets := sorted(tidy_targets(sources, changed)):
        return subprocess.run(["just", "lint", *targets]).returncode
    return 0


def lint_scope(files, jobs):
    components = {item["component"] for item in jobs["native"]}
    if jobs["lint"] and components.isdisjoint(CPP_COMPONENTS):
        components |= CPP_COMPONENTS
    roots = components | {"protocols", "toolkit"} if components & CPP_COMPONENTS else components
    scoped = {name for name in files if name.split("/")[0] in roots}
    if components.isdisjoint(UMBRIEL_CLIENTS):
        scoped = {name for name in scoped if not name.startswith("protocols/umbriel-ipc/")}
    return components, scoped


def main():
    files = tracked()
    if sys.argv[1:] == ["prose"]:
        return lint_prose(files)
    jobs, paths = selection()
    components, scoped = lint_scope(files, jobs)
    if sys.argv[1:] == ["prose-ci"]:
        if paths is not None:
            return lint_prose(files.intersection(paths))
        return lint_prose(files if components == COMPONENTS else scoped)
    if sys.argv[1:] != ["native"]:
        raise SystemExit("usage: lint.py prose|prose-ci|native")
    # Use a component build for isolated changes and component tags.
    components &= CPP_COMPONENTS
    if not components:
        return 0
    apps = components - {"toolkit"}
    os.environ["POLLEN_COMPONENT"] = "" if len(apps) > 1 else next(iter(apps), "toolkit")
    # Umbriel tags include the toolkit, but the compositor does not build it implicitly.
    if components == {"umbriel", "toolkit"}:
        subprocess.run(["just", "configure", "-Dtoolkit=true"], check=True)
    return lint_native(scoped, set(paths) if paths is not None else None)


if __name__ == "__main__":
    sys.exit(main())
