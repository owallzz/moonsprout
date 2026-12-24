# Android

Moonsprout builds for Android (arm64) on top of the Android kits that Aurora and Borealis already
ship. This is the first step of plan milestone M7 ([PORT_PLAN.md](PORT_PLAN.md)): the game, the
start menu and settings run with a controller or by touch.

## How it fits together

- **Native code.** With the NDK toolchain, CMake builds the game as a shared library, `libmain.so`
  (`CMakeLists.txt`, `if (ANDROID)`), instead of the `mppm` executable. Its entry point is still
  `main` in `port/main.cpp`; SDL renames it `SDL_main` and its Java activity calls it.
  `borealis_configure_android_application` writes `borealis-android.properties` into the build
  folder for Gradle.
- **APK.** `packaging/android` is a Gradle project. `app/build.gradle` applies Borealis' shared
  script (`extern/borealis/platforms/android/gradle/borealis-application.gradle`), which stages
  `libmain.so`, `libc++_shared.so`, SDL's, Aurora's and Borealis' Java sources and the assets.
- **Activity.** `MoonsproutActivity` extends `BorealisActivity` (SDL activity, immersive mode, the
  surface lifecycle Aurora needs, folder and file dialogs, persisted document permissions).
  `RestartActivity` runs in its own process and starts the game again when a setting asks for a
  restart (`port/launcher/restart.cpp`: an app cannot `exec` itself on Android). The arguments and the
  `MPPM_*` restart handoffs travel in a one-shot file in the app's private folder, not in the intent.
- **Resources.** `port/launcher/res` and `packaging/shaders/initial_pipeline_cache.db` go into the
  APK's assets. `SDL_GetBasePath()` is `./` on Android, and `SDL_IOFromFile` reads relative paths
  from the assets, so the launcher and Aurora's shader seed find them unchanged.
- **Data folder.** `SDL_GetPrefPath` is the app's internal storage (settings, saves, mods, the
  pipeline cache). The manifest registers Borealis' documents provider, so it shows up in the
  system Files app.
- **Disc.** "Choose disc image" opens the system document picker. The disc setting then holds a
  `content://` URI. The app keeps read access to it across restarts, and SDL opens it as a file
  (`port/launcher/disc.cpp` checks and fingerprints it through `borealis::io`).
- **Touch.** `port/launcher/touch_controls.cpp` draws an on-screen GameCube pad over the game and
  feeds the fingers to Aurora's virtual pad (Player 1). It is there from the start when no
  controller is connected, hides when one is used, and comes back at the next touch (Settings →
  Input → Touch; SETTINGS.md 4). A thumb dragged over the free right side turns the camera. The menus take taps as mouse clicks.
- **Back.** Android's Back button or gesture opens the in-game menu and steps back out of menus
  (`port/launcher/ui/input.cpp`). It never leaves the game; Home does.
- **Graphics.** Dawn over Vulkan. Dawn's prebuilt package is arm64 only, so the APK is
  `arm64-v8a` only. The manifest requires Vulkan 1.1.

## RecompLauncher

[RecompLauncher](https://recomplauncher.com) installs the release APK on Android and backs up and
syncs its saves. Android keeps the app's internal storage from every other app, so the APK carries
the launcher's save door: `com/recomplauncher/savedoor/RecompSaveDoor.java`, copied unchanged from
[its repository](https://github.com/elripalda/RecompLauncher/blob/main/docs/android/RecompSaveDoor.java)
(guide: its docs/DEVELOPERS.md, "Save door"). It is a content provider that answers only
RecompLauncher, checked by package name and signing certificate, and only for the folders the
manifest names. Players set nothing up, and the saves stay where they always were.

- **One save for phone and PC.** `android_saves_shared` in `recomplauncher.json` makes the phone use
  the PC's cloud saves. The launcher matches save places by position, so the door's folders in
  `AndroidManifest.xml` and `saves` in `recomplauncher.json` must stay the same list in the same
  order: today only `USA`. A pattern or a single file in `saves` would break the match. Settings
  and key bindings are left out: a PC's disc path and keys mean nothing on a phone.
- **Card images.** The Memory Card Image save format keeps its `.raw` files in `USA` too
  (`port/launcher/card_image.hpp`), so they are backed up with the rest.
- **While the game is in the background.** The launcher can replace the save then.
  `MoonsproutActivity` compares the save files when it comes back and starts the game again if they
  changed, so the old save in memory is never written over the new one.
- `recomplauncher.json` is read from the PC packages of a release; an APK has none.

## Building

Tools (Windows paths as on the development PC; any OS works):

- JDK 17 or newer (`winget install Microsoft.OpenJDK.21`).
- Android SDK command-line tools, then
  `sdkmanager "platform-tools" "platforms/android-37.0" "ndk/30.0.16248370"`.
  Set `ANDROID_HOME` to the SDK folder.
- Rust's Android target for nod: `rustup target add aarch64-linux-android`.
- CMake 3.25+ and Ninja (Visual Studio's copies work).

```sh
cmake -S . -B build/android-arm64 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=$ANDROID_HOME/ndk/30.0.16248370/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_shared \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo -DAURORA_SDL3_PROVIDER=vendor
cmake --build build/android-arm64 --target mppm
cd packaging/android && ./gradlew assembleDebug
```

The APK is `packaging/android/app/build/outputs/apk/debug/app-arm64-v8a-debug.apk`. Install it with
`adb install -r <apk>`. Another CMake build folder can be passed with `-PmppmBuildDir=<folder>` (relative to the repository), and
another NDK version with `ANDROID_NDK_VERSION`.

`tools/release/build-android.sh debug` does all of this on Linux (it installs the NDK, the platform
and the Rust target first); CI runs it and keeps the debug APK as an artifact.

## Release builds

`assembleRelease` shrinks the Java code (R8) and signs the APK when these are set:

| Variable | What |
|---|---|
| `MPPM_ANDROID_KEYSTORE` | Path of the keystore (`.jks`; a relative path is taken from the repository) |
| `MPPM_ANDROID_KEYSTORE_PASSWORD` | Its password |
| `MPPM_ANDROID_KEY_ALIAS` | The key's alias in it |
| `MPPM_ANDROID_KEY_PASSWORD` | The key's password |

Without them the APK is unsigned and cannot be installed. The release workflow builds it with
`tools/release/build-android.sh release` from four repository secrets: `ANDROID_KEYSTORE_BASE64`
(the keystore, base64), `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS` and `ANDROID_KEY_PASSWORD`.
Without `ANDROID_KEYSTORE_BASE64` a release is published without the APK, with a warning.

`cmake/mppm_android_version_code.cmake` works out the `versionCode` from the tag. It rises with every
release candidate and release: RecompLauncher offers an update only when the code is higher than
the installed one.

The key is the app's identity: every update must be signed with the same one, or Android refuses
to install it over the old version. Keep the keystore and its passwords backed up outside the
repository. To make one (once):

```sh
keytool -genkeypair -keystore moonsprout-release.jks -alias moonsprout -keyalg RSA -keysize 4096 \
  -validity 36500 -dname "CN=Moonsprout"
base64 -w0 moonsprout-release.jks | gh secret set ANDROID_KEYSTORE_BASE64
gh secret set ANDROID_KEYSTORE_PASSWORD   # and ANDROID_KEY_ALIAS (moonsprout), ANDROID_KEY_PASSWORD
```

## Running and debugging

- `adb logcat -s SDL SDL/APP mppm Moonsprout BorealisActivity` shows the native log. The game's stdout and
  stderr go to logcat under the tag `mppm`.
- Launch arguments, such as cvars, go in the intent. Debug builds only: in a release build the
  activity ignores them, since any app could send it an intent:
  `adb shell am start -n io.github.owallzz.moonsprout/.MoonsproutActivity --es borealis_args "--cvar input.backgroundInput=true"`.
- A disc copied into the app's own folder can be given directly:
  `adb push "Pikmin 2 (USA).iso" /data/local/tmp/p2.iso`, then
  `adb shell run-as io.github.owallzz.moonsprout cp /data/local/tmp/p2.iso files/`, and pass
  `/data/user/0/io.github.owallzz.moonsprout/files/p2.iso` in `borealis_args`. (Files the shell puts in
  `/sdcard/Android/data/...` are not readable by the app.)
- Emulators need host GPU Vulkan (`emulator -avd <name> -gpu host`). An x86_64 system image runs
  this arm64-only APK only through the emulator's ARM translation, which is slow; a real arm64
  device is the reference.

## Not done yet

- Pausing the game and audio cleanly when the app goes to the background.
- Online play is built in (the lobby uses Borealis' Android WebSocket client) but untested on a
  device.
