#!/usr/bin/env bash
# Builds the Flatpak and packs it into one .flatpak file for a release.
#   tools/release/package-flatpak.sh <version> <output dir> [flatpak-builder options...]
# Needs flatpak and flatpak-builder, and the runtimes the manifest names (add
# --install-deps-from=flathub --user to have flatpak-builder install them). Run from the root of a
# clone with tags and submodules. Works in build-flatpak/. See docs/FLATPAK.md.
set -euo pipefail
version=$1 out=$2
shift 2
id=io.github.owallzz.moonsprout
work=build-flatpak
mkdir -p "$out"

tools/release/check-flatpak-sources.sh
flatpak-builder --force-clean --ccache --state-dir="$work/state" --repo="$work/repo" "$@" \
    "$work/app" "packaging/flatpak/$id.yml"

files="$work/app/files"
tools/release/check-websocket.sh "$files/lib/moonsprout/moonsprout"
# The version comes from git describe, as in every other build.
want=${version/-/\~}
grep -qF "<release version=\"$want\"" "$files/share/metainfo/$id.metainfo.xml" || {
    echo "::error::the build is not version $version:"
    grep '<release ' "$files/share/metainfo/$id.metainfo.xml"
    exit 1
}

bundle="$out/Moonsprout-$version-linux-x86_64.flatpak"
# The runtime reference lets a player's Flatpak fetch the runtime when the bundle is installed.
flatpak build-bundle --arch=x86_64 --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo \
    "$work/repo" "$bundle" "$id" stable
ls -l "$bundle"
