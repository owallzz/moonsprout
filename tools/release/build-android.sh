#!/usr/bin/env bash
# Builds the Android APK (docs/ANDROID.md) on a Linux machine with the Android SDK (GitHub's Ubuntu
# runners have one): installs the NDK, platform and Rust target it needs, builds libmain.so with
# CMake, then the APK with Gradle.
#   tools/release/build-android.sh <debug|release> [build dir, default build/android-arm64]
# A release APK is signed when MPPM_ANDROID_KEYSTORE and its passwords are set
# (packaging/android/app/build.gradle), unsigned otherwise. Set CMAKE_C_COMPILER_LAUNCHER /
# CMAKE_CXX_COMPILER_LAUNCHER in the environment to use ccache.
set -euo pipefail
mode=${1:-} build=${2:-build/android-arm64}
case "$mode" in debug) task=assembleDebug ;; release) task=assembleRelease ;; *) echo "mode: debug or release" >&2; exit 2 ;; esac
repo=$(cd "$(dirname "$0")/../.." && pwd)
cd "$repo"

: "${ANDROID_HOME:=${ANDROID_SDK_ROOT:-}}"
[ -n "$ANDROID_HOME" ] || { echo "ANDROID_HOME is not set" >&2; exit 1; }
export ANDROID_HOME
export ANDROID_NDK_VERSION=${ANDROID_NDK_VERSION:-30.0.16248370}
platform=${ANDROID_COMPILE_PLATFORM:-android-37.0}

sdkmanager=$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager
[ -x "$sdkmanager" ] || { echo "sdkmanager not found at $sdkmanager" >&2; exit 1; }
# Newer command-line tools name packages with "/", older ones with ";", and an unknown name can still
# exit 0: try both spellings until the package is there.
sdk_install() { # $1 package (with ";"), $2 path that exists once it is installed
    local name log
    log=$(mktemp)
    for name in "$1" "${1//;//}"; do
        [ -e "$2" ] && break
        (yes || true) | "$sdkmanager" --install "$name" >>"$log" 2>&1 || true
    done
    if [ ! -e "$2" ]; then
        cat "$log" >&2
        echo "Android SDK package $1 did not install" >&2
        exit 1
    fi
    rm -f "$log"
}
(yes || true) | "$sdkmanager" --licenses >/dev/null 2>&1 || true
sdk_install "ndk;$ANDROID_NDK_VERSION" "$ANDROID_HOME/ndk/$ANDROID_NDK_VERSION/build/cmake/android.toolchain.cmake"
sdk_install "platforms;$platform" "$ANDROID_HOME/platforms/$platform"

rustup target add aarch64-linux-android

launchers=()
[ -n "${CMAKE_C_COMPILER_LAUNCHER:-}" ] && launchers+=(-DCMAKE_C_COMPILER_LAUNCHER="$CMAKE_C_COMPILER_LAUNCHER")
[ -n "${CMAKE_CXX_COMPILER_LAUNCHER:-}" ] && launchers+=(-DCMAKE_CXX_COMPILER_LAUNCHER="$CMAKE_CXX_COMPILER_LAUNCHER")
cmake -S . -B "$build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_HOME/ndk/$ANDROID_NDK_VERSION/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_shared \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo -DAURORA_SDL3_PROVIDER=vendor "${launchers[@]}"
cmake --build "$build" --target mppm

(cd packaging/android && ./gradlew "$task" --no-daemon -PmppmBuildDir="$build")
ls -l packaging/android/app/build/outputs/apk/"$mode"/
