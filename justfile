set positional-arguments

mode := "debug"
component := env("POLLEN_COMPONENT", "")
build_prefix := if component == "" { "build-" } else { "build-" + component + "-" }

# Component directories with C++ sources, for lint and format. Add each new component here.
sources := "toolkit protocols settings/src settings/tests"

default:
    @just --list

# Configure build-<m>: debug (default), release or asan. Warnings are errors here, not for packagers.
configure m=mode:
    #!/usr/bin/env bash
    set -euo pipefail
    args=(--buildtype={{ if m == "release" { "release" } else { "debug" } }} -Dwerror=true)
    if [[ "{{m}}" == "asan" ]]; then args+=(-Db_sanitize=address,undefined); fi
    component={{quote(component)}}
    case "$component" in
        "") ;;
        toolkit) args+=(-Dauto_features=disabled -Dtests=enabled -Dtoolkit=true) ;;
        *) args+=(-Dauto_features=disabled -Dtests=enabled "-D${component}=enabled") ;;
    esac
    if [[ -d "{{build_prefix}}{{m}}" ]]; then args+=(--reconfigure); fi
    meson setup "{{build_prefix}}{{m}}" "${args[@]}"
    ln -sfn "{{build_prefix}}{{m}}/compile_commands.json" compile_commands.json

build m=mode: (_configured m)
    meson compile -C "{{build_prefix}}{{m}}"

# Build and launch Settings against the source assets.
run *args: (_configured mode)
    meson compile -C "{{build_prefix}}{{mode}}" pollen-settings
    meson devenv -C "{{build_prefix}}{{mode}}" pollen-settings "$@"

# Regenerate the Settings category illustrations.
banners:
    node settings/tools/generate-banners.js

# Regenerate the Settings catalog from isolated exports and local source checkouts.
catalog defaults schema noctalia="../noctalia" umbriel="../umbriel":
    node settings/tools/generate-catalog.js {{quote(noctalia)}} {{quote(umbriel)}} {{quote(defaults)}} {{quote(schema)}}

# Exercise the Umbriel client on a private socket, optionally replaying a config dump.
check-umbriel dump="": (_configured mode)
    #!/usr/bin/env bash
    set -euo pipefail
    build="{{build_prefix}}{{mode}}"
    meson test -C "$build" --print-errorlogs settings-umbriel settings-umbriel-defaults
    if [[ -n {{quote(dump)}} ]]; then
        meson devenv -C "$build" "$PWD/$build/settings/settings-umbriel-test" "$(realpath -e {{quote(dump)}})"
    fi

# Build and run the unit tests. Extra arguments go to meson test: `just test debug log`.
test m=mode *args: (_configured m)
    meson test -C "{{build_prefix}}{{m}}" --print-errorlogs {{args}}

# clang-tidy over every component, or only the given files: `just lint toolkit/ui/style.cpp`.
lint *files: (_configured mode)
    #!/usr/bin/env bash
    set -euo pipefail
    meson compile -C "{{build_prefix}}{{mode}}" generated-headers
    if (($# > 0)); then
        pattern="$(realpath -e -- "$@" | sed 's/[.]/\\./g' | paste -sd'|')"
    else
        dirs="{{sources}}"
        pattern="$(realpath .)/(${dirs// /|})/.*"
    fi
    run-clang-tidy -quiet -p "{{build_prefix}}{{mode}}" -j "$(nproc)" '-warnings-as-errors=*' "^($pattern)$"

format: _check_formatter
    find {{sources}} \( -name '*.cpp' -o -name '*.h' \) -print0 | xargs -0 clang-format -i

format-check: _check_formatter
    find {{sources}} \( -name '*.cpp' -o -name '*.h' \) -print0 | xargs -0 clang-format --dry-run -Werror

_configured m:
    #!/usr/bin/env bash
    set -euo pipefail
    if [[ ! -f "{{build_prefix}}{{m}}/build.ninja" ]]; then just configure "{{m}}"; fi

_check_formatter:
    #!/usr/bin/env bash
    set -euo pipefail
    version="$(clang-format --version)"
    if [[ ! "$version" =~ version\ ([0-9]+)\. ]] || [[ "${BASH_REMATCH[1]}" -lt 23 ]]; then
        echo "error: formatting requires clang-format 23 or newer, found: $version" >&2
        exit 1
    fi
