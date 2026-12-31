set positional-arguments
set shell := ["bash", "-euo", "pipefail", "-c"]

mode := "debug"
component := env("POLLEN_COMPONENT", "")
# Nested just calls read this, so `just component=settings run` keeps its override.
export POLLEN_COMPONENT := component
build_prefix := if component == "" { "build-" } else { "build-" + component + "-" }

# Component directories with C++ sources, for lint and format. Add each new component here.
sources := "toolkit protocols settings/src settings/tests desktop greeter luciole pinentry calculator umbriel portal"

default:
    @just --list

# Configure debug (default), release or asan, followed by optional Meson setup arguments.
configure *args:
    #!/usr/bin/env bash
    set -euo pipefail
    m={{quote(mode)}}
    if [[ $# -gt 0 && "$1" != -* ]]; then m="$1"; shift; fi
    args=(-Dwerror=true)
    case "$m" in
        debug|release) args+=("--buildtype=$m") ;;
        asan) args+=(--buildtype=debug -Db_sanitize=address,undefined) ;;
        *) echo "error: unknown build mode $m, expected debug, release or asan" >&2; exit 1 ;;
    esac
    component={{quote(component)}}
    case "$component" in
        "") ;;
        toolkit) args+=(-Dauto_features=disabled -Dtests=enabled -Dtoolkit=true) ;;
        *) args+=(-Dauto_features=disabled -Dtests=enabled "-D${component}=enabled") ;;
    esac
    build="{{build_prefix}}$m"
    if [[ -d "$build" ]]; then
        args+=(--reconfigure)
        if [[ -n "${IN_NIX_SHELL:-}" && -n "${PKG_CONFIG_PATH:-}" ]]; then
            args+=("-Dpkg_config_path=${PKG_CONFIG_PATH//:/,}")
        fi
    fi
    meson setup "$build" "${args[@]}" "$@"
    ln -sfn "$build/compile_commands.json" compile_commands.json

# Build the enabled components.
build m=mode: (_configured m)
    meson compile -C "{{build_prefix}}{{m}}"

# Build and install release by default. Pass an optional mode, then Meson install options.
install *args:
    #!/usr/bin/env bash
    set -euo pipefail
    m=release
    case "${1:-}" in
        debug|release|asan) m="$1"; shift ;;
        ""|-*) ;;
        *) echo "usage: just install [debug|release|asan] [meson install options...]" >&2; exit 1 ;;
    esac
    just _configured "$m"
    exec meson install -C "{{build_prefix}}$m" "$@"

# Run a Pollen app, e.g. just run desktop, or just run release from desktop/.
run *args:
    #!/usr/bin/env bash
    set -euo pipefail
    app={{quote(component)}}
    case {{quote(invocation_directory())}} in
        "$PWD"/calculator|"$PWD"/calculator/*) app=calculator ;;
        "$PWD"/desktop|"$PWD"/desktop/*) app=desktop ;;
        "$PWD"/settings|"$PWD"/settings/*) app=settings ;;
        "$PWD"/luciole|"$PWD"/luciole/*) app=luciole ;;
    esac
    case "${1:-}" in
        desktop|settings|luciole|calculator|theme|msg) app="$1"; shift ;;
    esac
    case "$app" in
        desktop|theme|msg) executable="desktop/pollen-$app" ;;
        calculator) executable=calculator/pollen-calc ;;
        settings) executable=settings/pollen-settings ;;
        luciole) executable=luciole/luciole ;;
        *) echo "usage: just run <desktop|settings|luciole|calculator|theme|msg> [debug|release|asan] [args...]" >&2; exit 1 ;;
    esac
    m={{quote(mode)}}
    case "${1:-}" in
        debug|release|asan) m="$1"; shift ;;
    esac
    just _configured "$m"
    build="{{build_prefix}}$m"
    build_target="$executable"
    if [[ "$app" == desktop ]]; then build_target=desktop-runtime; fi
    ninja -C "$build" "$build_target"
    exec meson devenv -C "$build" "$PWD/$build/$executable" "$@"

# Regenerate guide and home page images, or preview with just screenshots --out /tmp/shots [group ...].
screenshots *args:
    python3 tools/screenshots/run.py "$@"

# Regenerate the Settings category illustrations.
banners:
    node settings/tools/generate-banners.js

# Build and run tests by suite or name: just test, just test desktop settings-model, just test asan session -v.
test *args:
    #!/usr/bin/env python3
    import itertools, json, os, subprocess, sys
    args = sys.argv[1:]
    mode = args.pop(0) if args and args[0] in ("debug", "release", "asan") else {{quote(mode)}}
    build = {{quote(build_prefix)}} + mode
    # Regenerating first makes the test list include suites added since the last build.
    for command in (["just", "_configured", mode], ["ninja", "-C", build, "--quiet", "build.ninja"]):
        if code := subprocess.call(command):
            sys.exit(code)
    suites = {}
    with open(f"{build}/meson-info/intro-tests.json") as file:
        for test in json.load(file):
            for suite in test["suite"]:
                project, _, name = suite.partition(":")
                suites.setdefault(name, []).append(f"{project}:{test['name']}")
    # Meson runs the intersection of --suite and test names, and accepts unknown suites.
    # Passing names runs every selection and rejects typos.
    names = list(itertools.takewhile(lambda arg: not arg.startswith("-"), args))
    options = args[len(names):]
    selected = [test for name in names for test in suites.get(name, [name])]
    os.execlp("meson", "meson", "test", "-C", build, "--print-errorlogs", *options, *selected)

# clang-tidy over every component, or only the given files: `just lint toolkit/ui/style.cpp`.
lint *files: (_configured mode)
    #!/usr/bin/env bash
    set -euo pipefail
    meson compile -C "{{build_prefix}}{{mode}}" generated-headers
    if (($# > 0)); then
        pattern="$(realpath -e -- "$@" | sed 's/[.]/\\./g' | paste -sd'|')"
    else
        dirs="{{sources}}"
        pattern="$(realpath .)/(${dirs// /|})/.*\.cpp"
    fi
    run-clang-tidy -quiet -p "{{build_prefix}}{{mode}}" -j "$(nproc)" '-warnings-as-errors=*' "^($pattern)$"

# Format the C++ sources in place.
format: _check_formatter
    find {{sources}} \( -name '*.cpp' -o -name '*.h' \) -print0 | xargs -0 clang-format -i

# Check C++ formatting without changing files.
format-check: _check_formatter
    find {{sources}} \( -name '*.cpp' -o -name '*.h' \) -print0 | xargs -0 clang-format --dry-run -Werror

# Check the punctuation rules in documentation.
lint-prose:
    python3 .github/scripts/lint.py prose

_configured m:
    #!/usr/bin/env bash
    set -euo pipefail
    build="{{build_prefix}}{{m}}"
    if [[ ! -f "$build/build.ninja" || ! -f "$build/meson-info/intro-buildoptions.json" ]]; then
        just configure "{{m}}"
    elif [[ -n "${IN_NIX_SHELL:-}" && -n "${PKG_CONFIG_PATH:-}" ]]; then
        # Meson keeps the original search paths when Ninja regenerates a build.
        # Only additions require a refresh. An older shell can still use the rebuilt targets.
        python3 - "$build" <<'PY'
    import json, os, sys
    build = sys.argv[1]
    with open(f"{build}/meson-info/intro-buildoptions.json") as file:
        cached = next(option["value"] for option in json.load(file) if option["name"] == "pkg_config_path")
    paths = [path for path in os.environ["PKG_CONFIG_PATH"].split(":") if path]
    if set(paths).difference(":".join(cached).split(":")):
        os.execlp("meson", "meson", "setup", "--reconfigure", build, "-Dpkg_config_path=" + ",".join(paths))
    PY
    fi

_check_formatter:
    #!/usr/bin/env bash
    set -euo pipefail
    version="$(clang-format --version)"
    if [[ ! "$version" =~ version\ ([0-9]+)\. ]] || [[ "${BASH_REMATCH[1]}" -lt 23 ]]; then
        echo "error: formatting requires clang-format 23 or newer, found: $version" >&2
        exit 1
    fi
