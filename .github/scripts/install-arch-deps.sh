#!/usr/bin/env bash
set -euo pipefail
packages=(
    base-devel meson ninja pkgconf python just clang mold
    wayland wayland-protocols libglvnd libxkbcommon
    freetype2 fontconfig noto-fonts cairo pango harfbuzz glib2
    librsvg libwebp libjxl lcms2 nlohmann-json stb
)
if [[ $1 == calculator || $1 == desktop || $1 == greeter || $1 == luciole || $1 == portal || $1 == umbriel || $1 == all ]]; then
    packages+=(tomlplusplus)
fi
if [[ $1 == portal || $1 == umbriel || $1 == all ]]; then
    packages+=(libdrm mesa libei dbus)
fi
if [[ $1 == portal || $1 == all ]]; then
    packages+=(sdbus-cpp libpipewire)
fi
if [[ $1 == umbriel || $1 == all ]]; then
    packages+=(wlroots0.20 libdisplay-info libinput libxcb xcb-util-wm pixman libpng jemalloc)
fi
if [[ $1 == greeter || $1 == all ]]; then
    packages+=(pam)
fi
if [[ $1 == pinentry || $1 == all ]]; then
    packages+=(libassuan libgpg-error)
fi
if [[ $1 == settings || $1 == all ]]; then
    packages+=(libxcrypt libxcursor libpipewire)
fi
if [[ $1 == luciole || $1 == all ]]; then
    packages+=(
        glib-networking gvfs dbus shared-mime-info libheif
        libpng acl libarchive xz curl libxml2 ffmpeg ffmpegthumbnailer poppler 7zip bat
    )
fi
if [[ $1 == calculator || $1 == desktop || $1 == all ]]; then
    packages+=(libqalculate)
fi
if [[ $1 == desktop || $1 == all ]]; then
    packages+=(
        sdbus-cpp polkit curl libical libsecret libsodium libpipewire wireplumber
        libsndfile libxml2 md4c jemalloc
    )
fi
pacman -S --noconfirm --needed "${packages[@]}"
