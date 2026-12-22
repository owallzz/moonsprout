# Updates

Moonsprout looks for a new release when the start menu opens (if the player agreed to it), and can
install it. Nothing is downloaded before the player presses **Update Now**.

| Copy | What it does |
|---|---|
| Windows, portable zip or installer | Installs updates itself |
| Linux, tar.gz or AppImage | Installs updates itself |
| macOS, Android | Tells the player and opens the release page |
| Installed for all users, or in a folder the player can't write to | Tells the player and opens the release page |
| Built from source | Tells the player at most; never replaces itself |
| Started by RecompLauncher | Off: RecompLauncher updates it |
| Flatpak | Tells the player, opens the release page and shows the `flatpak install` command |
| Built with `-DMPPM_SELF_UPDATE=OFF` | Off: the package updates it |

"Off" means GitHub is not contacted at all, not even by Check Now.

## For packagers

Configure with `-DMPPM_SELF_UPDATE=OFF` when something else delivers new versions. The option also
turns the check off.

Leave it on for the Flatpak. That is a file on the release page, not on Flathub, so nothing else tells the
player about a new one. Moonsprout recognises the sandbox by `/.flatpak-info`. It never installs an update
there: `/app` is read-only. The player downloads the newer `.flatpak` and runs
`flatpak install --user <file>`. The sandbox needs `--share=network` for the check. The release page opens
through the desktop's OpenURI portal, which needs no permission.

## Which release is offered

- A release version (`0.2.0`) is offered newer releases.
- A prerelease (`0.2.0-rc.1`) is offered newer prereleases and releases.
- A build from source asks for releases only.

Prereleases up to and including 0.1.0-rc.10 asked for releases only, so they never see a prerelease.
Their players update by hand once.

## How an update is installed

The code is in `port/launcher/`: `update_check` finds the release, `self_update` runs the update,
`update_core` moves the files, and `update_window` is the UI.

1. **Download.** The file for this kind of copy, over HTTPS, from this repository's release. The
   release job names the files (`tools/release/package-*`), and `update_core::asset_name` must match.
2. **Check.** Its SHA-256 must equal the digest in GitHub's release data. A file that doesn't match
   is deleted. Without a digest nothing is installed.
3. **Unpack** into `.moonsprout-update/new/` beside the program. Unsafe paths, links, and anything
   that would land on `data/` are refused.
4. **Swap**, at the start of the next run, before the game opens any file. The old files are renamed
   into `.moonsprout-update/old/` and the new ones into place. The program itself goes last.
5. **Watch.** The old version starts the new one and waits. The new one confirms after three seconds
   of drawing the menu or the game, and the old files are removed at the next chance.

The update goes back to the old version when

- a file can't be moved;
- the new version doesn't start, or stops with an error before it confirmed;
- the computer stopped during the swap (at the next start);
- nobody was watching and the new version started twice without confirming.

The start menu then says what happened.

Each file is replaced in one step, so none is ever missing, and a file is on the disk before the journal
says so. Two cases can still need a hand, if the computer stops at exactly that moment: between the last
DLLs and the program (an old program may not start with a new DLL), and on FAT or exFAT, where a file takes
two renames. The old files are then in `.moonsprout-update/old/`: move them back beside the program.

## What is never touched

Only the files a release has are replaced. Settings, saves, mods and texture packs are in the data
folder: `%APPDATA%\mppm` or `~/.local/share/mppm`, or `data/` for a portable copy. `portable.txt` is
left as it is, so an update never changes where a copy keeps its data. An AppImage keeps its file name.

## What the check protects against

The digest comes from GitHub over HTTPS, so a damaged download or a changed file on the download
server is caught. It does not protect against someone who can publish releases in this repository:
the builds are not signed.

## Tests

- `update_core_test` (CTest label `unit`): packages, the swap, the rollback after every step, the
  journal and the watched start.
- By hand: `MPPM_UPDATE_MOCK=available:v9.9.9`, `MPPM_UPDATE_PACKAGE=<file>`,
  `MPPM_UPDATE_DIGEST=sha256:<hex>` and `MPPM_UPDATE_TEST=install` run an update without GitHub and
  without input (`self_update.hpp`). The program must be a packaged copy.
