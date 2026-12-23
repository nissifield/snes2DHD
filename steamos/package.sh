#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
binary=$(realpath "${1:?pass path to built snes2dhd}")
out=$(realpath -m "${2:?pass output directory}")
id=io.github.nissifield.snes2DHD
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
app=$work/app
mkdir -p "$out"
flatpak build-init "$app" "$id" org.gnome.Platform org.gnome.Platform 50
files=$app/files
mkdir -p "$files/lib" "$files/bin"
python3 -B tools/desktop/bundle.py "$binary" "$work/app.tar.gz"
tar -xf "$work/app.tar.gz" -C "$files/lib"
dir=$files/lib/snes2dhd
strip --strip-unneeded "$dir/snes2dhd" "$dir/liblauncher_pad.so"
rm "$dir/install.py" "$dir/README.txt"
cp steamos/README.txt "$dir/"
ln -s ../lib/snes2dhd/launcher.py "$files/bin/snes2dhd"
install -Dm644 "$dir/logo-512.png" "$files/share/icons/hicolor/512x512/apps/$id.png"
install -Dm644 steamos/snes2dhd.desktop "$files/share/applications/$id.desktop"
flatpak build-finish "$app" --command=snes2dhd --share=ipc --socket=wayland --socket=x11 \
    --env=SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1 \
    --socket=pulseaudio --device=dri --device=input --filesystem=/run/udev:ro \
    --filesystem='~/Games/snes2DHD:create'
flatpak build --runtime --readonly "$app" sh -ec '
    ldd -r /app/lib/snes2dhd/snes2dhd /app/lib/snes2dhd/liblauncher_pad.so > /tmp/links 2>&1
    if grep -E "not found|undefined symbol" /tmp/links; then exit 1; fi
'
flatpak build --runtime --readonly "$app" python3 -I - < steamos/test-library.py
flatpak build-export "$work/repo" "$app" stable
flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
    "$work/repo" "$out/snes2DHD-Preview4-SteamOS-r7-x86_64.flatpak" "$id" stable
