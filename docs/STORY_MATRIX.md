# Story smoke matrix

The determinism harness proves that a run replays the same way; it does not say whether every part
of the story can be reached at all. The story smoke test does that. One run jumps straight from the
title into one part of story mode, plays it with scripted input, and ends with a pass or fail line.
`tools/story/story_matrix.py` runs every part in turn and writes a matrix.

## One run

```sh
MPPM_SKIP_LAUNCHER=1 MPPM_STORY_TEST=cave:1:2 ./build-pc/mppm "<Pikmin 2 (USA).iso>" --headless-ticks
```

`MPPM_SKIP_LAUNCHER=1` is needed: with a disc on the command line the start menu would otherwise hold
the run before the title. The run leaves the title for Story, skips the file select and sets up a development save: every
course open, every cutscene marked as seen, every Pikmin type known, 40 flowered Pikmin of each
colour in the Onions (so a day never starts in extinction) and day 10. Then it goes to the target:

| Target | What it does | Passes when |
|---|---|---|
| `area:C` | Course C above ground (0 Valley of Repose, 1 Awakening Wood, 2 Perplexing Pool, 3 Wistful Wild): loads it as a new day and plays. | The area is still running after `MPPM_STORY_TICKS` reads. |
| `area:C:enter` | The same, then enters the course's first cave through its entrance (the real cave-in path and movie). | The cave's first floor is running after half of `MPPM_STORY_TICKS`. |
| `cave:C:K` | Cave K (0-based, in the course's caveinfo order) of course C, loaded as a cave save would load it, with 25 red, blue and yellow Pikmin. On each floor it plays, then goes down the hole (the real hole-in movie and floor load, the save screen taken as answered). On the last floor it takes the geyser out. | Every floor loaded in turn and the cave result screen came up. |
| `zukan:teki` / `zukan:pellet` | The world map, then the Piklopedia or the Treasure Hoard from there, with every entry shown (`TZukanBase::mShowAllObjects`), stepped down with the d-pad. | Still running after 4 × `MPPM_STORY_TICKS` reads; the log lists each entry shown. |
| `ending:debt` / `ending:complete` | The Valley of Repose, then the ending as the repay demo enters it at the end of a day (debt paid, or every treasure): movie, credits, final results, with A pressed now and then. | Still in the ending after 4 × `MPPM_STORY_TICKS` reads; the log lists each ending step. |

In areas and caves, A is pressed every 90 reads so that message boxes do not hold the run.

| Environment | Effect |
|---|---|
| `MPPM_STORY_TEST` | The target. Unset: the test is off and every hook does nothing. |
| `MPPM_STORY_TICKS` | Pad reads to play on each area or floor (default 900, 30 s of game time). |
| `MPPM_STORY_PIKMIN` | Pikmin in the squad on the `cave` targets (default 99; more than 100 needs the `cheat.pikminLimit` cvar). |
| `MPPM_STORY_TIMEOUT` | The most pad reads to wait for an expected state (default 9000). |

Output: `mppm: story: state <name>` on each state change, `floor N of M loaded`, `piklopedia entry
N`, `ending step N`, and last `mppm: story: RESULT <target> PASS|FAIL <detail>`. Exit code 0 is a
pass and 10 a fail; a crash ends the run as any crash does (abort, or exit 5 under
`--headless-ticks`), and the matrix script counts a run with no result line within its timeout as a
hang.

The hooks are `PC_ONLY` and compiled out of the matching build: `JUTGamePad::read` (input and the
driver), `FileState::exec` (the jump), `CaveState::exec` (the save screen after a hole) and the
title hook in `port/game/net/vs_boot.cpp`. The code is in `port/game/story/story_test.cpp`.

## The matrix

```sh
python3 tools/story/story_matrix.py --disc "<Pikmin 2 (USA).iso>"
```

runs all 26 targets (4 areas, 4 cave entries, 14 caves, 2 Piklopedia views, 2 endings; Perplexing
Pool's fifth caveinfo entry is the unused `test` cave and is left out) and writes
`story-matrix.md`, `story-matrix.json` and one log per target in `story-matrix_logs/`. `--only`
picks targets, `--ticks` sets `MPPM_STORY_TICKS` and `--timeout` the seconds before a run counts
as hung. On Windows run it from a Developer PowerShell after building; the default executable is
`build-pc\mppm.exe`. On Windows each run is started on a separate, invisible desktop, so no game
window pops up while the matrix runs; `--show` puts the windows back on the normal desktop.

## What it does not cover

It jumps past the file select and plays with scripted input, so it proves that each area, floor,
transition and ending loads and runs, not that a player can reach it: treasures, bosses and the
debt counter are not played for. The ending targets reach the credits and results without the real
final collection. A full playthrough recording replayed through the determinism harness is the next
step for that.

## Frame times

`MPPM_FRAME_PERF=<file.csv>` writes where each game tick's time went (the columns are described in
`port/frame_perf.hpp`). `tools/pc/fifo_bench.py` runs `cave` targets with many Pikmin, alternating
the variants (by default the threaded and the inline GX command processing, `MPPM_GX_THREAD`), and
prints the medians with the lowest and highest round:

```sh
python3 tools/pc/fifo_bench.py --disc "<Pikmin 2 (USA).iso>" --rounds 6 --scenes cave:0:0 cave:1:0
```

The runs are headless: they draw every tick but present nothing. On a CPU with several L3 caches pin
the runs to one of them with `--cpus` (Windows), or the numbers fall into two groups.
