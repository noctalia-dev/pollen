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

# Refresh Settings from isolated exports and local source checkouts.
snapshots defaults schema noctalia="../noctalia" umbriel="../umbriel":
    node settings/tools/snapshot.js {{quote(noctalia)}} {{quote(umbriel)}} {{quote(defaults)}} {{quote(schema)}}

# Validate an actual Settings save over Umbriel's packaged configuration.
check-umbriel binary="../umbriel/build-debug/umbriel" defaults="../umbriel/examples/config.toml": (_configured mode)
    #!/usr/bin/env bash
    set -euo pipefail
    build="{{build_prefix}}{{mode}}"
    meson compile -C "$build" settings-umbriel-test
    root=$(mktemp -d)
    trap 'rm -rf -- "$root"' EXIT
    export HOME="$root" TMPDIR="$root" XDG_RUNTIME_DIR="$root/run" XDG_CONFIG_HOME="$root/config"
    export XDG_CACHE_HOME="$root/cache" XDG_DATA_HOME="$root/data" XDG_STATE_HOME="$root/state"
    unset UMBRIEL_SOCKET DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
    mkdir -m 700 "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" "$XDG_STATE_HOME"
    ln -s "$(realpath -e {{quote(defaults)}})" "$root/defaults.toml"
    mkdir -m 700 "$XDG_STATE_HOME/pollen"
    printf '[include]\nfiles = ["defaults.toml", "state/pollen/umbriel.toml"]\n' > "$root/config.toml"
    meson devenv -C "$build" "$PWD/$build/settings/settings-umbriel-test" --write-sample "$XDG_STATE_HOME/pollen/umbriel.toml"
    dbus-run-session -- {{quote(binary)}} config validate -c "$root/config.toml"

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
