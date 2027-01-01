#!/usr/bin/env bash
# harness: outputs=2
# The last buffer to arrive must not take keyboard focus from the selected lock prompt.
set -euo pipefail
source "$UMBRIEL_HARNESS_LIB"

mapfile -t displays < <("$UMBRIEL" outputs --json | jq -r '.[].name')
check_focus() {
  local expected=$1 order=$2 log=$UMBRIEL_RUNTIME_DIR/$2.log
  mkfifo "$log.control"
  exec {control}<> "$log.control"
  LOG_LOCK_INPUT=1 "$UMBRIEL_LOCK_CLIENT" --defer-commit <&"$control" > "$log" 2>&1 &
  local client=$!
  await_lines "$log" 'configured$' 1
  if [[ $order == reverse ]]; then
    echo commit-last >&"$control"
    await_lines "$log" 'committed-last$' 1
  fi
  echo commit >&"$control"
  await_lines "$log" 'locked$' 1
  await_lines "$log" "keyboard-output $expected$" 1
  echo unlock >&"$control"
  wait "$client"
  exec {control}>&-
  if [[ $(grep -c '^keyboard-enter$' "$log") != 1 ]]; then
    echo "focus moved between lock surfaces: $(cat "$log")"
    exit 1
  fi
}

check_focus "${displays[0]}" automatic
"$UMBRIEL" config set general.lock_output "'${displays[1]}'" >/dev/null
check_focus "${displays[1]}" reverse
"$UMBRIEL" config set general.lock_output "'disconnected'" >/dev/null
check_focus "${displays[0]}" fallback
