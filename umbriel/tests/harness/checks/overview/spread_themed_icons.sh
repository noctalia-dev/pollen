#!/usr/bin/env bash
# Themed icons load in one pass. An unreadable icon file between two good ones does not take the later one with it.
set -euo pipefail
source "$UMBRIEL_HARNESS_LIB"

readonly THEME="$XDG_DATA_HOME/icons/hicolor"
mkdir -p "$THEME/scalable/apps"
cat > "$THEME/index.theme" <<'THEME'
[Icon Theme]
Name=Hicolor
Directories=scalable/apps
[scalable/apps]
Size=128
MinSize=1
MaxSize=512
Type=Scalable
THEME
square() {
  echo "<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16'><rect width='16' height='16' fill='$2'/></svg>" \
    > "$THEME/scalable/apps/$1.svg"
}
square harness-first '#ff00ff'
echo 'not an image' > "$THEME/scalable/apps/harness-broken.svg"
square harness-last '#00ffff'

cat >> "$UMBRIEL_CONFIG" <<'TOML'
[animation]
enabled = false
[colors]
background = "#000000FF"
[overview]
shortcuts = false
titles = false
[overview.spread]
show_app_icon = true
workspace_strip = false
TOML
"$UMBRIEL" msg config-reload
for app in harness-first harness-broken harness-last; do
  APP_ID=$app FILL_COLOR=0xFF404040 "$UMBRIEL_UNMAP_CLIENT" "$app" 300 200 > "$UMBRIEL_RUNTIME_DIR/$app.log" 2>&1 &
  await_window "$app"
done
"$UMBRIEL" msg overview-open spread

# The helper runs outside the compositor, so `settle` does not wait for it.
readonly image="$UMBRIEL_RUNTIME_DIR/spread.png"
for _ in $(seq 100); do
  grim "$image"
  first=$("$UMBRIEL_PIXEL_PROBE" "$image" count 'r > 0.8 && g < 0.2 && b > 0.8')
  last=$("$UMBRIEL_PIXEL_PROBE" "$image" count 'r < 0.2 && g > 0.8 && b > 0.8')
  ((first == 48 * 48 && last == 48 * 48)) && exit 0
  sleep 0.05
done
echo "expected two 48 px icons, got $first and $last matching pixels"
exit 1
