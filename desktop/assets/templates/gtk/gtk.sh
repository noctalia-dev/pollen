#!/usr/bin/env bash
# gtk.sh apply <gtk-3.0|gtk-4.0> <dark|light>: load pollen-theme.css from the user's gtk.css.
# gtk.sh undo <gtk-3.0|gtk-4.0>: remove that import and the files Pollen generated.
set -euo pipefail

dir="${XDG_CONFIG_HOME:-$HOME/.config}/$2"
css="$dir/gtk.css"
import='@import url("pollen-theme.css");'

theme_exists() {
    local base dirs
    IFS=: read -ra dirs <<< "${XDG_DATA_HOME:-$HOME/.local/share}:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
    [ -d "$HOME/.themes/$1" ] && return
    for base in "${dirs[@]}"; do
        [ -d "$base/themes/$1" ] && return
    done
    return 1
}

apply() {
    # The generated CSS imports this file, and GTK rejects the stylesheet when it is missing.
    [ -e "$dir/pollen-extensions.css" ] || : > "$dir/pollen-extensions.css"

    if ! grep -Eqs '^[[:space:]]*@import.*pollen-theme\.css' "$css"; then
        local content=''
        [ ! -e "$css" ] || content=$(cat "$css")
        # A link to a read-only file, such as one in the Nix store, becomes a local copy.
        if [ -L "$css" ] && [ ! -w "$css" ]; then
            rm "$css"
        fi
        # Last, so the palette wins over earlier colors.
        printf '%s\n' "${content:+$content$'\n\n'}$import" > "$css"
    fi

    # GTK 3 apps only use these colors with a theme that reads them.
    local theme=adw-gtk3-dark
    [ "$1" = light ] && theme=adw-gtk3
    if theme_exists "$theme"; then
        if command -v gsettings > /dev/null; then
            gsettings set org.gnome.desktop.interface gtk-theme "$theme"
        elif command -v dconf > /dev/null; then
            dconf write /org/gnome/desktop/interface/gtk-theme "'$theme'"
        fi
    fi
}

undo() {
    if grep -qsxF "$import" "$css"; then
        local content
        content=$(grep -vxF "$import" "$css" || true)
        printf '%s' "${content:+$content$'\n'}" > "$css"
    fi
    rm -rf -- "$dir/pollen-theme.css" "$dir/pollen-extensions.css" "$dir/pollen-extensions"
}

case "$1" in
    apply) apply "$3" ;;
    undo) undo ;;
esac
