# The mod browser

**Mods > Browse Mods** on the start menu shows mods from a list on the internet, installs them and
tells the player about new versions. This page describes the list, what is checked and how to test your
own entry.

## The list

The default list is [owallzz/moonsprout-mods](https://github.com/owallzz/moonsprout-mods), read from
`https://raw.githubusercontent.com/owallzz/moonsprout-mods/main/index.json`. It holds only the list.
Authors host their own zips and open a pull request there; its README has the steps.

```json
{
  "format": 1,
  "mods": [
    {
      "id": "my-arena",
      "name": "My Arena",
      "version": "1.0.0",
      "author": "Your name",
      "description": "One or two sentences about what it changes.",
      "mppm": ">=0.1",
      "affects": "gameplay",
      "homepage": "https://example.com/my-arena",
      "download": "https://example.com/my-arena-1.0.0.zip",
      "size": 12345,
      "sha256": "64 hex digits"
    }
  ]
}
```

`id`, `version`, `download`, `size` (bytes) and `sha256` are required. `id`, `version`, `name`, `author`,
`description`, `mppm` and `affects` follow the rules of [mod.json](README.md#3-modjson). Addresses must
be `https`. Unknown keys are ignored. An entry that breaks a rule is left out, with the reason in the log;
the others stay. The list may have at most 2000 mods and 2 MB, and a zip at most 256 MB.

A new `format` number is only for a change that older versions could not read. They then say that the list
needs a newer Moonsprout.

## Another list

**Settings > Interface > Mod List** (`mods.indexUrl`, environment `MPPM_MOD_INDEX_URL`) takes another
`https` address, or the path of a list file on this computer. Builds can change the default with the CMake
cache string `MPPM_DEFAULT_MOD_INDEX_URL`.

With a list file on this computer, `download` may also be a file path, relative to the list. That is how to
try an entry before you publish it. `tests/mods/index-fixture/make.py` makes a small example list.

## The zip

`mod.json` is at the top of the zip or inside one folder at the top. Stored and deflated entries work;
encrypted zips do not.

## What is checked

The list and the zip are both untrusted. In order:

1. The download stops when it grows past `size`.
2. Size and SHA-256 must match the list. If not, the file is deleted.
3. `mod.json` must have the listed `id` and `version` and pass the usual checks.
4. Only the files that `mod.json` lists are unpacked, and only if their path passes the
   [path rules](README.md#4-paths-keys-and-case). A name such as `../../file` is refused, so nothing is
   written outside the mod's own folder. No file may be longer than the zip says.
5. The unpacked mod is read like any other mod. Only a mod without errors is moved into the mods folder.

The checksum shows that the zip is the one that was listed. It says nothing about who made it.

## Installing and updating

- A new mod is installed turned off, also when `load_order.txt` still has it on from an earlier time.
- An update keeps the mod's place in the load order and whether it is on. The replaced version moves to
  `mods/.previous/<id>`, with any change the player made to it. The next update of the same mod
  replaces that copy.
- If anything fails, the installed version and its copy in `.previous` stay. If the computer stops while a
  mod is being replaced, the next start puts the old version back.
- A mod folder that is a link to another folder is never replaced.
- Mods can only be installed at the start menu, not in an online lobby or match, or with `--no-mods`. An
  install that is still running when a game starts is dropped.

## Update notices

At the start menu Moonsprout reads the list once per start and shows a message when an installed mod has a
newer version. It does so only when at least one mod is installed, **Check for Updates** and **Check for Mod
Updates** (`mods.checkForUpdates`) are on, and the first-run question was answered. It never installs anything by itself.
Copies that RecompLauncher keeps up to date don't ask that question, so there the list is read only when
the browser is opened.

The request sends nothing about the player or their mods: the whole list is downloaded and compared on
this computer. The mod's author's server sees a download, as for any file from a website.
