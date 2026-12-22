# Speedrun timer

An optional run timer with automatic splits and a personal best, drawn by the overlay beside the
FPS counter. It is off by default (Settings > Interface > Speedrun > Speedrun Timer) and only
reads the game: with it on or off the game plays exactly the same, and the matching build is
untouched (the game-side query is `port/game/run_state.cpp`, built only for PC).

| Piece | Where |
|---|---|
| Rules (start, splits, finish, best) | `port/launcher/speedrun_core.{hpp,cpp}`, tested by `tests/speedrun_test.cpp` (CTest label `unit`) |
| Run clock, personal best file, finish toasts | `port/launcher/speedrun.{hpp,cpp}` |
| The pill | `port/launcher/overlay.cpp` (`update_speedrun`), styles in `res/rml/ingame.rcss` |
| Story state from the game | `p2_game_run_state` (`port/include/p2_host.h`, `port/game/run_state.cpp`) |

## Timing

- **Start**: a file is picked on file select and the game reaches day 1. The run is dated from the
  frame the file select closed. A save that loads on a later day starts nothing.
- **Splits**: the end of every day ("Day N"), in the field or in a cave. With **Split on Cave
  Sublevels** on, also every sublevel left by a hole or a geyser ("Day N - Sublevel K"; a second
  cave on the same day is numbered "(2)").
- **Finish**: the repay cutscene hands over to the ending ("Debt repaid").
- **Reset**: back to the title or file select before the finish. A finished time stays on screen
  until the next run starts.

The clock is real time, loads and cutscenes included. Time the port itself holds the game (Pause
While Menu Is Open with the F1 menu up, Pause in Background while the window is unfocused) is left
out, since a console has no such pause. The game's own pause menu counts.

## Personal best

The finished run with the lowest total is kept in `<user data>/speedrun.json` with its split times
by name, and each later split shows its difference from it for a few seconds (green and "−" when
ahead, red and "+" when behind). A run with any cheat on at any point (any `cheat.*` setting away
from its default, or Fast Forward) is timed but never becomes the best; the pill gets a yellow rim.
Settings > Interface > Clear Personal Best forgets it.

```json
{ "version": 1, "best": { "total": 5025300, "splits": { "Day 1": 812400, "Debt repaid": 5025300 } } }
```

Each kind of run keeps a best of its own: `speedrun.json` for normal runs,
`speedrun-vanilla.json` under Vanilla Rules, and `speedrun-seed-<seed in 8 hex digits>.json` for a
set seed (for example `speedrun-seed-1A2B3C4D.json`). Clear Personal Best clears the one in use.

# The rest of the speedrun kit

Settings > Interface > Speedrun also has the tools below. Each is off by default; with all of them
off the game plays exactly as on the GameCube.

| Piece | Where |
|---|---|
| Seed text, derivation | `port/launcher/seed.{hpp,cpp}` (shared with a future randomizer), tested by `tests/speedrun_test.cpp` |
| Cave seed hook | `p2_game_cave_seed` (`port/game/run_state.cpp`), called on the `createRandomMap` line of `src/plugProjectKandoU/baseGameSection.cpp`; host side `p2_host_cave_seed` (`speedrun.cpp`); `p2_rng_seed_thread` (`port/sdk/msl_compat.c`) |
| Vanilla Rules lock | `speedrun_overlay()` / `lock_speedrun_mode()` (`port/launcher/settings.cpp`), entered by `speedrun::on_game_boot` |
| Vanilla Rules saves | `p2_host_card_setup` (`speedrun.cpp`), called before `CARDInit` in `src/sysGCU/memoryCard.cpp`; the Save Manager shows the same folder |
| LiveSplit commands | `port/launcher/livesplit_core.{hpp,cpp}` (pure, tested); connection thread in `livesplit.{hpp,cpp}` |
| Original HUD | `port/launcher/video.cpp` (`apply_aspect`) |

## Set seed

`interface.speedrunSeed`. With a seed set, every cave sublevel's layout (its rooms, treasures and
enemies as the generator places them) comes from that seed, so a route can be practised or raced on
the same caves. Story mode only; challenge mode, versus and online games are never seeded (the
setting is forced off online, `Net::Forced` with an empty value).

- **Seed text**: `0x` and up to eight hex digits (`0x1A2B3C4D`), digits only for a decimal number
  up to 4294967295 (eight digits included: `12345678` is decimal), eight hex digits with at least
  one letter without `0x` (`1A2B3C4D`), or any other text (hashed with FNV-1a 32, so words work).
  Spaces around it are ignored; empty is off. The log shows the seed as `0x1A2B3C4D`, the form to
  share; the personal best file name has the same eight digits without `0x`.
- **Per sublevel**: `seed::derive(seed, "cave:" + <caveinfo file>, <sublevel index>)`, so each
  sublevel of each cave has a stream of its own and the order caves are visited in does not
  matter. The log shows each one: `speedrun: set seed: tutorial_1.txt sublevel 1 seed 0x...`.
- **How**: the game generates a sublevel inside its load, on the DVD thread, whose `rand()` draws
  normally come from the shared OTHER stream (`p2_net.h`). `p2_rng_seed_thread` gives that thread a
  stream of its own starting at the sublevel's seed for the generation; without a seed the hook
  puts the thread back on OTHER, so nothing else changes. Online sessions do not need it: their
  DVD hand-off already keeps those draws on SIM.

## Vanilla Rules

`interface.speedrunVanilla`, applied when the game boots (a restart in game; on the start menu it
applies at Play, or by a short relaunch once the game has booted behind the menu). Offline only.

- **Settings**: a `speedrun mode` overlay (priority 500, above the command line and the environment,
  below netplay) locks every `Net::Synced` setting to its default (all of `cheat.*` today, and any
  gameplay setting marked Synced later, with no change to this code), plus Fast Forward off and no
  set seed. Locked rows say "Locked by Vanilla Rules speedrun mode."
- **Saves**: the memory card lives in `<user data>/speedrun/` (`speedrun/USA/Card A/` for the GCI
  folder, `speedrun/MemoryCardA.USA.raw` for a card image), so a run starts from its own file
  select and never overwrites a normal save. The Save Manager shows that folder while the mode is
  on.
- **Personal best**: `speedrun-vanilla.json`.

## Races

A preset can lock Set Seed, Vanilla Rules, the cheats, the gameplay options and the randomizer to the
same values for every racer, and show a code to compare: see PRESETS.md. The race lock sits at
priority 450, below this mode's, so a race preset can turn Vanilla Rules on.

## LiveSplit

`interface.speedrunLiveSplit` and `interface.speedrunLiveSplitAddress` (default
`localhost:16834`; `host`, `host:port` and `[ipv6]:port` work). Needs the Speedrun Timer on. In
LiveSplit: right-click > Control > Start TCP Server, and compare against Game Time.

The port sends LiveSplit Server's text commands, one per line:

| When | Commands |
|---|---|
| a run starts | `reset`, `starttimer`, `initgametime`, `pausegametime`, `setgametime H:MM:SS.fff` |
| while it runs | `setgametime` every 250 ms of run time |
| a split (the finish too) | `setgametime <split time>`, `split` |
| abandoned before the finish | `reset` |

Game Time is the port's run clock, the same time as the in-game pill (loads count, time the port
holds the game does not); LiveSplit's Real Time is its own clock. A finished run stays up in
LiveSplit until the next run starts. The connection runs on a thread of its own and is retried
every 3 seconds (a connect gives up after 1.5 s); after it (re)connects the run in progress is sent
again from its start, so LiveSplit catches up (Real Time then counts from the reconnect; a run that
already finished is not sent again). A connection LiveSplit closes is noticed within a second. The
Speedrun section's LiveSplit Status row shows the connection.

## Original HUD

`interface.speedrunOriginalHud` keeps the HUD in its original centred 4:3 place whatever HUD Layout
says (HUD Layout is greyed out while it is on). For capture and route tools that read the screen,
such as CaveGen layouts, also set Video > Aspect Ratio to Original (4:3).
