#!/usr/bin/env bash
# Installs a finished build into /app. The Flatpak manifest runs this inside the build sandbox
# (packaging/flatpak/io.github.owallzz.moonsprout.yml); it is not for use on its own.
#   tools/release/install-flatpak.sh <source dir> <build dir>
set -euo pipefail
src=$(realpath "$1") build=$(realpath "$2")
id=$FLATPAK_ID app=$FLATPAK_DEST
cd "$src"

# Here, because flatpak-builder strips the binary afterwards.
tools/release/check-websocket.sh "$build/mppm"

# The game finds res/ and the shader list next to its executable (SDL_GetBasePath), so everything
# goes into one folder and bin/ only links to it.
install -Dm755 "$build/mppm" "$app/lib/moonsprout/moonsprout"
cp -r "$build/res" "$app/lib/moonsprout/res"
install -Dm644 "$build/initial_pipeline_cache.db" -t "$app/lib/moonsprout"
mkdir -p "$app/bin"
ln -s ../lib/moonsprout/moonsprout "$app/bin/moonsprout"

# The manifest renames these two to the app ID.
install -Dm644 packaging/linux/moonsprout.desktop -t "$app/share/applications"
for size in 16 32 48 64 128 256 512; do
    install -Dm644 "port/launcher/res/img/icon-$size.png" "$app/share/icons/hicolor/${size}x$size/apps/moonsprout.png"
done

# Software centres show the version from the newest <release>. Its date is the commit's, so the same
# commit always gives the same file. "~" sorts prereleases before the release.
version=$(sed -n 's/^#define MPPM_VERSION_STRING "\(.*\)"$/\1/p' "$build/generated/mppm_version.h")
[ -n "$version" ] || { echo "no version in mppm_version.h" >&2; exit 1; }
date=$(git log -1 --format=%cs)
type=stable
case "$version" in *-*) type=development ;; esac
metainfo="$app/share/metainfo/$id.metainfo.xml"
install -Dm644 "packaging/flatpak/$id.metainfo.xml" "$metainfo"
sed -i "s|^ *<!-- tools/release/install-flatpak.sh.*|    <release version=\"${version/-/\~}\" date=\"$date\" type=\"$type\"/>|" "$metainfo"
grep -q '<release version=' "$metainfo"

# collect-licenses.sh looks for the dependencies where CMake would have downloaded them.
for dep in _flatpak-deps/*/; do
    dir="$build/_deps/$(basename "$dep")-src"
    mkdir -p "$dir"
    find "$dep" -maxdepth 1 -type f \( -iname 'LICENSE*' -o -iname 'COPYING*' -o -iname 'COPYRIGHT*' \) -exec cp -t "$dir" {} +
done
licenses="$app/share/licenses/$id"
install -Dm644 LICENSE.MD "$licenses/LICENSE.txt"
tools/release/collect-licenses.sh "$build" "$licenses/third-party"
