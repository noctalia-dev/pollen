#!/usr/bin/env bash
# Rebuild the splash artwork from Pollen's original wallpaper and logo.
# Run from anywhere; the wallpaper defaults to a pollen-wallpapers checkout next to this repository.
set -euo pipefail
cd "$(dirname "$0")/.."
wallpaper="${1:-../../pollen-wallpapers/sculpted_drift_dark.webp}"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

# Preserve the original logo geometry and orange; use a brighter frame for
# legibility against the dark wallpaper.
sed -e 's/#8a8a8a/#d0cbc3/g' -e 's/width="64" height="64"/width="420" height="420"/' ../brand/logo/pollen-mark.svg > "$tmp/mark.svg"

cat > "$tmp/halo.svg" <<'SVG'
<svg xmlns="http://www.w3.org/2000/svg" width="1200" height="900" viewBox="0 0 1200 900">
  <defs>
    <radialGradient id="plate">
      <stop offset="0" stop-color="#201e1b" stop-opacity=".99"/>
      <stop offset=".8" stop-color="#1e1b18" stop-opacity=".95"/>
      <stop offset="1" stop-color="#27231e" stop-opacity=".86"/>
    </radialGradient>
    <linearGradient id="rim" x1="0" x2="1" y1="0" y2="1">
      <stop stop-color="#f5dcb6" stop-opacity=".5"/>
      <stop offset=".5" stop-color="#e4b171" stop-opacity=".10"/>
      <stop offset="1" stop-color="#fd9900" stop-opacity=".4"/>
    </linearGradient>
    <radialGradient id="vignette">
      <stop offset=".35" stop-color="#151412" stop-opacity="0"/>
      <stop offset="1" stop-color="#151412" stop-opacity=".6"/>
    </radialGradient>
  </defs>
  <rect width="1200" height="900" fill="url(#vignette)"/>
  <circle cx="600" cy="450" r="337" fill="none" stroke="#f1e4cc" stroke-opacity=".13"/>
  <circle cx="600" cy="450" r="304" fill="none" stroke="#f1e4cc" stroke-opacity=".2" stroke-dasharray="1 13" stroke-linecap="round" stroke-width="2"/>
  <circle cx="600" cy="450" r="265" fill="url(#plate)" stroke="url(#rim)" stroke-width="1.5"/>
  <circle cx="600" cy="450" r="253" fill="none" stroke="#e3d5c3" stroke-opacity=".08"/>
  <circle cx="600" cy="113" r="3.5" fill="#e8aa62"/>
  <circle cx="600" cy="787" r="3.5" fill="#e8aa62"/>
</svg>
SVG

magick "$wallpaper" -resize '1200x900^' -gravity center -extent 1200x900 \
  -fill '#171512' -colorize 20% \
  \( -background none "$tmp/halo.svg" \) -compose over -composite \
  \( -background none "$tmp/mark.svg" -resize 420x420 \) -gravity center -compose over -composite \
  -strip -quality 88 sites/main/static/images/pollen-artwork.webp

magick sites/main/static/images/pollen-artwork.webp -resize 720x540 -strip -quality 86 sites/main/static/images/pollen-artwork-small.webp

# A 1200×630 social preview with the same Pollen identity.
magick -size 1200x630 xc:'#161513' \
  \( sites/main/static/images/pollen-artwork.webp -resize '640x630^' -gravity center -extent 640x630 \) \
  -gravity east -compose over -composite \
  -gravity west -font DejaVu-Sans-Bold -fill '#e8a650' -pointsize 25 -annotate +64-160 'NOCTALIA.DEV' \
  -fill '#f5f1eb' -pointsize 94 -annotate +58-51 'Pollen' \
  -font DejaVu-Sans -fill '#d2c8b9' -pointsize 29 -annotate +64+57 'Desktop environment for Linux' \
  -fill '#a59e93' -pointsize 22 -annotate +64+121 'An open source Wayland desktop.' \
  -strip -quality 88 sites/main/static/images/social-preview.webp
