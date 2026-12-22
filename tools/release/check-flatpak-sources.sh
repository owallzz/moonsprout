#!/usr/bin/env bash
# Fails unless the Flatpak manifest pins the same dependencies as the CMake build. The Flatpak is built
# without network, from the manifest's copies, so a version bump in only one place would go unnoticed.
#   tools/release/check-flatpak-sources.sh
# Run from the repository root with the submodules checked out.
set -euo pipefail
manifest=packaging/flatpak/io.github.owallzz.moonsprout.yml
versions=extern/aurora/cmake/AuroraDependencyVersions.cmake
cmake_files=(extern/aurora/extern/CMakeLists.txt extern/borealis/CMakeLists.txt cmake/mppm_net_transport.cmake)
fail=0 checked=0

while read -r url sha; do
    checked=$((checked + 1))
    case "$url" in
        */encounter/dawn/releases/download/*) var=AURORA_DAWN_VERSION ;;
        */encounter/nod/releases/download/*) var=AURORA_NOD_VERSION ;;
        *) var= ;;
    esac
    if [ -n "$var" ]; then # prebuilt packages: the tag is in the URL, and Aurora has no checksum
        tag=$(sed -n "s/^_aurora_dependency_version($var \"\([^\"]*\)\".*/\1/p" "$versions")
        [[ -n "$tag" && "$url" == *"/download/$tag/"* ]] || { echo "::error::$manifest has $url, but Aurora uses ${tag:-an unknown version}"; fail=1; }
    elif ! grep -qiF "SHA256=$sha" <<<"$(grep -hF -A1 "URL $url" "${cmake_files[@]}")"; then
        echo "::error::$manifest pins $url ($sha), which no CMake file asks for"
        fail=1
    fi
done < <(awk '$1 == "url:" { url = $2 } $1 == "sha256:" { print url, $2; url = "none" }' "$manifest")

# A manifest that this script can no longer read must not count as a match.
pins=$(grep -c "sha256:" "$manifest" || true)
[[ "$checked" -gt 0 && "$checked" = "$pins" ]] || { echo "::error::read $checked of the $pins checksums in $manifest"; fail=1; }
[ "$fail" = 0 ] && echo "OK: the Flatpak manifest pins the CMake build's dependencies"
exit "$fail"
