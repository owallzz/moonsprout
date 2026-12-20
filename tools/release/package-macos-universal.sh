#!/usr/bin/env bash
# Merges the arm64 and x86_64 packages that package-macos.sh made into one universal package: the
# two Moonsprout binaries are joined with lipo, everything else in the app must be identical.
#   tools/release/package-macos-universal.sh <version> <dir with both arch zips> <output dir>
# Writes Moonsprout-<version>-macos-universal.dmg and .zip (the zip with recomplauncher.json, for
# RecompLauncher). Run from the repository root on macOS. The app is ad-hoc signed, not notarized.
set -euo pipefail
version=$1 in=$2 out=$3
name="Moonsprout-${version}-macos-universal"
mkdir -p "$out"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

for arch in arm64 x86_64; do
    mkdir -p "$work/$arch"
    ditto -x -k "$in/Moonsprout-${version}-macos-${arch}.zip" "$work/$arch"
done
arm="$work/arm64/Moonsprout.app" intel="$work/x86_64/Moonsprout.app"
bin=Contents/MacOS/Moonsprout

lic=Contents/Resources/licenses
# Only the binary and the license notices may differ between the two apps; a difference anywhere
# else would be lost. The notices can differ because Aurora takes some dependencies prebuilt for one
# arch and builds them from source for the other (nod: prebuilt for arm64, built with Corrosion for
# x86_64), so the universal app gets the notices of both.
if ! diff -r -q -x Moonsprout -x _CodeSignature -x licenses "$arm" "$intel"; then
    echo "error: the arm64 and x86_64 apps differ in more than the binary and licenses (above)" >&2
    exit 1
fi

mkdir -p "$work/dmg"
app="$work/dmg/Moonsprout.app"
ditto "$arm" "$app"

index=THIRD-PARTY-NOTICES.txt
for f in "$intel/$lic"/*; do
    n=$(basename "$f")
    [ "$n" = "$index" ] && continue
    if [ ! -e "$app/$lic/$n" ]; then
        cp "$f" "$app/$lic/$n"
    elif ! cmp -s "$f" "$app/$lic/$n"; then
        echo "error: $lic/$n differs between the arm64 and x86_64 apps" >&2
        exit 1
    fi
done
# The index: arm64's, then the x86_64 lines it lacks (on a line of their own).
if [ -s "$app/$lic/$index" ] && [ -n "$(tail -c 1 "$app/$lic/$index")" ]; then
    echo >> "$app/$lic/$index"
fi
grep -v -x -F -f "$arm/$lic/$index" "$intel/$lic/$index" >> "$app/$lic/$index" || true
lipo -create "$arm/$bin" "$intel/$bin" -output "$app/$bin"
lipo "$app/$bin" -verify_arch arm64 x86_64
lipo -info "$app/$bin"
codesign --force --deep --sign - "$app"

cp tools/release/README-release.txt "$work/dmg/README.txt"
cp "$app/Contents/Resources/licenses/THIRD-PARTY-NOTICES.txt" "$work/dmg/"
ln -s /Applications "$work/dmg/Applications"
# RecompLauncher's zip: Moonsprout.app and recomplauncher.json at the top, nothing else.
zip_out="$(cd "$out" && pwd)/$name.zip"
rm -f "$zip_out"
(cd "$work/dmg" && zip -qry "$zip_out" Moonsprout.app)
zip -qj "$zip_out" recomplauncher.json

hdiutil create -volname "Moonsprout" -srcfolder "$work/dmg" -ov -format UDZO "$out/$name.dmg"
ls -l "$out"
