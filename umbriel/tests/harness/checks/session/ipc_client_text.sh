#!/usr/bin/env bash
# harness: xwayland=true
# Clients choose titles, app IDs, and layer namespaces, and the bytes need not be UTF-8. Listing them to a subscriber
# must not end the session, and Latin-1 text from X11 is shown as its author wrote it.
set -euo pipefail
source "$UMBRIEL_HARNESS_LIB"

readonly X_CLIENT="${UMBRIEL_XWAYLAND_FOCUS_CLIENT:-./build-debug/umbriel/tests/xwayland-focus-client}"
readonly CLIENT="${UMBRIEL_UNMAP_CLIENT:-./build-debug/umbriel/tests/unmap-client}"
readonly EVENTS="$UMBRIEL_RUNTIME_DIR/ipc-client-text.jsonl"

"$UMBRIEL" subscribe windows > "$EVENTS" &

await_window() {
  for _ in $(seq 60); do
    if "$UMBRIEL" windows --json | jq -e "any(.[]; $1)" > /dev/null \
      && jq -e -s "last | .data | any(.[]; $1)" "$EVENTS" > /dev/null 2>&1; then
      return 0
    fi
    sleep 0.1
  done
  echo "no window satisfies $1: $("$UMBRIEL" windows --json)"
  exit 1
}

mkfifo "$UMBRIEL_RUNTIME_DIR/ipc-client-text.fifo"
exec {control}<> "$UMBRIEL_RUNTIME_DIR/ipc-client-text.fifo"
APP_ID=$'caf\xe9' "$X_CLIENT" $'MiniPC - ra\xedz' passive <&"$control" > /dev/null 2>&1 &
await_window '.title == "MiniPC - raíz" and .app_id == "café"'

# wlroots refuses an invalid title from a native client, but not an invalid app ID.
APP_ID=$'bad\xb7id' "$CLIENT" native-text > /dev/null 2>&1 &
await_window '.title == "native-text" and .app_id == "bad\ufffdid"'

echo "client text in any encoding is listed as UTF-8 and leaves the session running"
