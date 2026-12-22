# Flatpak

Each release has a `Moonsprout-<version>-linux-x86_64.flatpak`: one file that installs Moonsprout in
Flatpak's sandbox. The app ID is `io.github.owallzz.moonsprout`, the same as on Android.

It isn't on Flathub. The manifest was written with AI assistance, which
[Flathub's rules](https://docs.flathub.org/docs/for-app-authors/requirements#generative-ai-policy)
don't allow, so **don't submit this manifest there**.

## Playing

You need [Flatpak](https://flatpak.org/setup/) and a Vulkan driver. Download the file, then:

```sh
flatpak install --user ./Moonsprout-<version>-linux-x86_64.flatpak
flatpak run io.github.owallzz.moonsprout
```

The first install also downloads the runtime (org.freedesktop.Platform) from Flathub. After that,
Moonsprout is in your application menu.

**Updating:** download the newer `.flatpak` and run the same `flatpak install` command. Your settings,
saves and mods stay. `flatpak update` updates the runtime, but not Moonsprout itself, because the file
doesn't come from a repository. If Flatpak says this version is already installed, you have it.
Keep to either `--user` or your software centre: they can install two separate copies.

**Disc image:** use **Choose Disc Image**. Your desktop's file dialog gives Moonsprout access to that
one file and remembers it. Dropping the image onto the window only works if your file manager
supports Flatpak's file transfer. An `.nfs` image is several files, so give Moonsprout its whole folder:
`flatpak override --user --filesystem=/path/to/folder:ro io.github.owallzz.moonsprout`.
In a terminal, pass a disc with
`flatpak run --file-forwarding io.github.owallzz.moonsprout @@ /path/to/disc.iso @@`.

**Settings, saves and mods** are in `~/.var/app/io.github.owallzz.moonsprout/data/mppm`, with mods in its
`mods` folder. The AppImage and tar.gz use `~/.local/share/mppm` instead, which the sandbox can't see.
To bring everything over, start the Flatpak once, close it, and run:

```sh
cp -r ~/.local/share/mppm/. ~/.var/app/io.github.owallzz.moonsprout/data/mppm/
```

Then choose the disc image again. To move only the saves, use the Save Manager.

**Controllers don't work?** Flatpak older than 1.15.6 (Ubuntu 24.04 has 1.14) doesn't know the
controller permission. This gives Moonsprout all devices instead:

```sh
flatpak override --user --device=all io.github.owallzz.moonsprout
```

The same command is needed for controller features that talk to the hardware directly.

**Uninstalling:** `flatpak uninstall io.github.owallzz.moonsprout`. Add `--delete-data` to delete the
settings and saves too.

## Permissions

| Permission | Why |
|---|---|
| `--socket=wayland`, `--socket=fallback-x11`, `--share=ipc` | The window. X11 only where there is no Wayland. |
| `--device=dri` | Vulkan |
| `--device=input` | Controllers |
| `--socket=pulseaudio` | Sound (PulseAudio or PipeWire) |
| `--share=network` | Online play, texture pack downloads, LiveSplit |

There is no file system access: disc images come through the file dialog.

## Building

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
tools/release/package-flatpak.sh <version> dist --install-deps-from=flathub --user
```

`<version>` must be what `git describe --tags --match 'v*'` gives, without the `v`: `0.2.0` on the tag
`v0.2.0`, and `0.2.0-5-g1a2b3c4` five commits later. Use a normal clone with submodules and tags, not a
`git worktree`: the build copies the folder and reads the version from its `.git`.

- `packaging/flatpak/io.github.owallzz.moonsprout.yml` is the manifest. The build has no network, so
  the manifest lists every dependency that the runtime doesn't have, with its checksum. When Aurora or
  borealis moves to a new version, change it there too: `tools/release/check-flatpak-sources.sh` fails
  until both match.
- SDL3, libcurl (with `wss://`), FreeType, SQLite, fmt, zstd, zlib and libpng come from the runtime.
  Dawn and nod are the prebuilt packages that the other Linux builds use.
- `tools/release/install-flatpak.sh` puts the files into `/app`, inside the sandbox.
- Raise `runtime-version` before the runtime reaches its end of life, about two years after its release.

## Updates inside the sandbox

`/app` is read-only, so nothing in Moonsprout may try to replace the program in a Flatpak. Code that
installs updates has to check for `/.flatpak-info`, which every Flatpak sandbox has.
