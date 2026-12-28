# One sandboxed session, started by compare.py: session.sh <luciole>. Sources scenario.sh, which uses the helpers below.
# The window is 1080x700 at 100,10 on a 1280x720 screen; pointer positions are screen positions.
LUC=$1
B=/mnt/ui
export HOME=$B/home XDG_RUNTIME_DIR=$B/run XDG_CONFIG_HOME=$B/config XDG_CACHE_HOME=$B/cache
export XDG_DATA_HOME=$B/data XDG_STATE_HOME=$B/state TZ=UTC GVFS_DISABLE_FUSE=1
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent
unset DISPLAY WAYLAND_DISPLAY UMBRIEL_SOCKET DBUS_SESSION_BUS_ADDRESS
F=$HOME/files
mkdir -p "$B"/{config,cache,data,state} "$F"/{alpha/one/two,beta,gamma,zed}
mkdir -m 700 "$XDG_RUNTIME_DIR"
: > "$B/umbriel.toml"
for i in 1 2 3 4 5; do echo "text $i" > "$F/note$i.txt"; done
for i in 1 2 3; do echo "$i" > "$F/zed/note-z$i.txt"; done
echo a > "$F/alpha/inside.txt"
find "$HOME" -depth -exec touch -d '2026-01-02 03:04:05' {} +

WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 LIBGL_ALWAYS_SOFTWARE=1 \
  dbus-run-session -- umbriel -c "$B/umbriel.toml" -s "$LUC $F" > "$B/log" 2>&1 &
sleep 7
export WAYLAND_DISPLAY=wayland-0

# key <wtype arguments>
key() { wtype -s 250 "$@" -s 50; sleep 0.4; }
# c <key> [seconds]: Ctrl and the key, then wait
c() { key -M ctrl -k "$1" -m ctrl; sleep "${2:-0.8}"; }
# ptr <step>...: x,y | down | up | scroll<n> | wait; buttons take R, M or B (back). The pointer leaves when it is done,
# which closes an open menu, so a menu needs `wait` steps for as long as it is used.
ptr() { "$B/pointer" "$@"; }
# click <x,y> [R|M]
click() { ptr "$1" "down$2" "up$2"; sleep 0.4; }
shots=0
shot() { sleep 0.3; shots=$((shots + 1)); grim -g "100,10 1080x700" "$B/shot-$(printf %02d $shots).png"; }

key -k Escape; key -k Escape; ptr 1000,500; sleep 0.5
. "$B/scenario.sh"
