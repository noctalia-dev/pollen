set positional-arguments

mode := "debug"
# Component directories with C++ sources, for lint and format. Add each new component here.
sources := "toolkit"

default:
    @just --list

# Configure build-<m>: debug (default), release or asan. Warnings are errors here, not for packagers.
configure m=mode:
    #!/usr/bin/env bash
    set -euo pipefail
    args=(--buildtype={{ if m == "release" { "release" } else { "debug" } }} -Dwerror=true)
    if [[ "{{m}}" == "asan" ]]; then args+=(-Db_sanitize=address,undefined); fi
    if [[ -d "build-{{m}}" ]]; then args+=(--reconfigure); fi
    meson setup "build-{{m}}" "${args[@]}"
    ln -sfn "build-{{m}}/compile_commands.json" compile_commands.json

build m=mode: (_configured m)
    meson compile -C "build-{{m}}"

# Build and run the unit tests. Extra arguments go to meson test: `just test debug log`.
test m=mode *args: (_configured m)
    meson test -C "build-{{m}}" --print-errorlogs {{args}}

# clang-tidy over every component, or only the given files: `just lint toolkit/ui/style.cpp`.
lint *files: (_configured mode)
    #!/usr/bin/env bash
    set -euo pipefail
    meson compile -C "build-{{mode}}" generated-headers
    if (($# > 0)); then
        pattern="$(realpath -e -- "$@" | sed 's/[.]/\\./g' | paste -sd'|')"
    else
        dirs="{{sources}}"
        pattern="$(realpath .)/(${dirs// /|})/.*"
    fi
    run-clang-tidy -quiet -p "build-{{mode}}" -j "$(nproc)" '-warnings-as-errors=*' "^($pattern)$"

format: _check_formatter
    find {{sources}} \( -name '*.cpp' -o -name '*.h' \) -print0 | xargs -0 clang-format -i

format-check: _check_formatter
    find {{sources}} \( -name '*.cpp' -o -name '*.h' \) -print0 | xargs -0 clang-format --dry-run -Werror

_configured m:
    #!/usr/bin/env bash
    set -euo pipefail
    if [[ ! -f "build-{{m}}/build.ninja" ]]; then just configure "{{m}}"; fi

_check_formatter:
    #!/usr/bin/env bash
    set -euo pipefail
    version="$(clang-format --version)"
    if [[ ! "$version" =~ version\ ([0-9]+)\. ]] || [[ "${BASH_REMATCH[1]}" -lt 23 ]]; then
        echo "error: formatting requires clang-format 23 or newer, found: $version" >&2
        exit 1
    fi
