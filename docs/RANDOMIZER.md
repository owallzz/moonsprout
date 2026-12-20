# Randomizer

An opt-in, seeded randomizer for the story mode. From one seed it can move cave treasures between
caves, swap cave floor layouts, and (experimental) swap the yellow and blue Onions. It is off by
default. A game with it off is the unchanged game.

Nothing from the game ships with Moonsprout. The randomizer reads the cave files from your own disc
image when the game starts and serves the changed copies through the same virtual-disc overlay as
data mods (`port/mods/`). Your image is never written.

## Turning it on

Settings > Gameplay > **Randomizer** (needs a restart):

| Setting | What it does |
|---|---|
| Randomizer | Master switch. Off by default. |
| Seed | Any text or number. Empty picks a random seed on the next start and saves it here, so you can see it and play it again. |
| Shuffle Treasures | Moves cave treasures between caves (on by default). |
| Shuffle Cave Layouts | Moves floor layouts between floors (on by default). |
| Swap Onions | **Experimental**, shown with Advanced Settings. See [Onions](#onions-experimental). |
| Permalink | Paste a permalink from someone else. It overrides the seed and the three options above. |
| This Game's Permalink | The permalink of the running game, or Off. |

A **permalink** looks like `MSR1-XXXXX-XXXXX-XXXXX-XXXXX`. It holds the format version, the options
and the 64-bit seed, with a checksum, so a typo is caught instead of giving a different game. Case,
dashes and spaces don't matter, and `O`, `I` and `L` read as `0`, `1` and `1`. The same permalink
gives the same game on every system.

For scripted and headless runs, `--rando <permalink>` (or `--rando=<permalink>`), or the environment
variable `MPPM_RANDO=<permalink>`, turns it on for that run and overrides the settings.
`MPPM_RANDO=0` (or `off`) turns it off.

When it is on, the game prints one line to stderr:

```
mppm: rando: on, permalink MSR1-...: 14 cave files changed, 71 layouts moved, spoiler <path>
```

and writes a **spoiler log** to `randomizer/spoiler-<permalink>.txt` in the Moonsprout data folder
(`%APPDATA%\mppm` on Windows, `~/.local/share/mppm` on Linux, `~/Library/Application Support/mppm`
on macOS). It lists every story cave floor with its layout (and where that came from) and its
treasures. If anything goes wrong (a cave file can't be read, the overlay refuses a file, the
completability check fails), a `mppm: rando: off: <reason>` line says why and the game runs
unchanged.

## What changes

**Treasures.** The treasures that lie in caves (`ItemInfo` entries, name and weight together) are
shuffled between the story caves in two pools: the Valley of Repose, Awakening Wood and Perplexing
Pool caves together, and the Wistful Wild caves on their own, so nothing from the last area is
needed earlier and the other way round. Every treasure is placed exactly once, and each floor keeps
its number of treasures. Treasures that enemies carry (bosses, `TekiInfo` drops) stay where they
are. A floor's treasure maximum (`f003`) is raised when its new set guarantees more.
Some treasures never move: the Spherical Atlas (`map01`), which opens the Awakening Wood, stays
in the Emergence Cave, and so does any entry that isn't one plain treasure on one sublevel (an
entry for a range of sublevels, or with more than one copy or random copies).

**Layouts.** A floor's layout is its unit set (`f008`), lighting (`f009`) and sky box (`f00A`),
plus the room count (`f005`), corridor ratio (`f006`) and floor types (`f011`, `f013`) that belong to it. A
layout only moves to a floor it fits:

- the floor's spawn points: it must have a start, a hole or geyser spot, and every kind of spawn
  point the floor's enemies and treasures need (read from the units' `layout.txt`),
- alcoves, if the floor puts enemies in them (`CapInfo`); like the game, only units named `item…`
  count as alcoves (they also hold treasures),
- room for every treasure: a plain enemy that finds no spot is only left out, but a lost treasure
  would make the game unfinishable. The game places guaranteed enemies in list order, so a
  treasure an enemy carries needs a spot for each guaranteed enemy of its spawn type listed up to
  it; the layout must have filled at least that many on its own floor. Ground treasures must be no
  more than on its own floor, and ground treasures plus the alcoves up to the last treasure carrier
  in `CapInfo` no more than its own floor's (enemies that fall from the sky can share an alcove, so
  they don't count for the layout's own floor). Carriers are told apart the way the game reads
  them: `Enemy_treasure`, where `Enemy` is one of the game's enemy names,
- water only goes to caves that already have water, so you have Blue Pikmin there.

Boss and other special floors (`f012` set), entries that cover several sublevels, and floors whose
units can't be read keep their layouts. Enemies, gates, the hole or geyser, and clogged holes stay with the floor, not the
layout.

**Completability.** After shuffling, the randomizer parses its own output again and checks that:
every file parses; enemy, gate and alcove lists are unchanged; treasure pools hold exactly the
same treasures; fixed treasures are where they were; every floor can spawn what it needs and can fit its guaranteed treasures; every
layout is used once and only where it fits; and options that are off moved nothing. If a check
fails, the randomizer stays off for that run.

A moved layout can put a treasure next to the pod. Taking a treasure to the pod while the "Final
Floor" sign is still showing left the treasure cutscene waiting forever (the sign put the cave HUD
back over the appraisal screen). That soft lock is fixed for every game, randomized or not
(`src/plugProjectKandoU/baseGameSectionKantei.cpp`, PC only).

## Onions (experimental)

The red Onion stays in the Valley of Repose. With **Swap Onions** on, the Onion you find in the
Awakening Wood is yellow and the one in the Perplexing Pool is blue, and the wild Pikmin by each
are recoloured to match. The Onion-discovery cutscenes fall back to the Onion itself if there is no
Pikmin of the right colour nearby.

It is experimental because the Awakening Wood Onion and its wild Pikmin stand in a pond. Yellow
Pikmin there drown, so you have to reach them quickly, and losing them all may leave that Onion
unwoken. The Perplexing Pool Onion can be reached without crossing water. Leave the option off for a guaranteed normal route.

## Online play, replays and mods

The randomizer's files are folded into the content hash, so online play and replays only match
players with the same permalink (and the same mods). Data mods load first: the randomizer reads the
modded cave files and randomizes those, and its files replace a mod's copy of the same cave file.

Known limit: the online lobby shown before the game boots doesn't know the permalink yet, so the
mismatch shows once the game starts.

## Code

| Piece | Where |
|---|---|
| PRNG (splitmix64, xoshiro256**) | `port/rando/pure/prng.hpp` |
| Permalinks and seeds | `port/rando/pure/permalink.{hpp,cpp}` |
| `caveinfo` reader and writer (edits keep every other byte) | `port/rando/pure/caveinfo.{hpp,cpp}` |
| `stages.txt`, unit lists, `layout.txt`, `waterbox.txt`, RARC/Yaz0 | `port/rando/pure/gamedata.{hpp,cpp}` |
| Shuffles, completability check, spoiler log | `port/rando/pure/rando.{hpp,cpp}` |
| Reading the disc, the overlay, the log line | `port/rando/rando.cpp`, `port/include/p2_rando.h` |
| Onion and wild Pikmin colour hooks | `src/plugProjectKandoU/onyonMgr.cpp`, `genPiki.cpp`, `navi_demoCheck.cpp` (PC only) |
| Settings | `port/launcher/settings.{hpp,cpp}`, `port/launcher/rando_settings.cpp`, `ui/settings_window.cpp` |

`port/rando/pure/` uses no Aurora or SDL, and no `std::` random distributions, so the result for a
permalink doesn't depend on the platform or the standard library. `tests/rando_test.cpp` (CTest
label `unit`, `ninja -C build-pc rando_test`) tests it on small made-up files: PRNG reference
values, permalink round trips and rejections, the readers, determinism, the treasure pools and the
completability check.

Changing what a permalink means (a different shuffle for the same seed) needs a new permalink
version, so old permalinks keep their games.
