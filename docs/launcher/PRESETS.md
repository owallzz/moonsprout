# Presets and races

A **preset** is a small file with your settings in it. Send it to someone and they can have the same
settings. A preset can also lock the settings that change the game, for a **race**.

Settings > Tools > **Preset Manager** (Settings > Interface > Speedrun > **Race** opens it too), on the
start menu or in game.

## Presets

| Do this | And |
|---|---|
| Your Settings > Save as Preset | your settings as they are now join the list, under the name you type |
| Export Preset... | saves the preset as a `.json` file to send |
| Import Preset..., or drop the file on the window | adds it to the list; nothing changes yet |
| Use This Preset | changes your settings to the preset's. Each group (Video, Input, Audio, Gameplay, Cheats, Interface, Speedrun, Randomizer) can be left as it is, and shows how many settings would change |
| Delete Preset... | removes it from the list |

Using a preset first keeps your settings as "Before the last preset" in the list, so it can be undone.
Presets live in `presets/` in the data folder.

**What a preset holds**: every setting except the ones about you or your computer. The disc, graphics
backend, save format, window size, audio device, player name, lobby server, LiveSplit connection,
update check and everything under Tools > Developer are never written to a preset and never taken from
one. Controller bindings are not settings and are not in it either.

## Races

Everyone imports the same preset and picks **Start Race...** on the start menu. From then on:

- Every setting that changes the game is locked to the preset: all cheats, Skip Cutscenes, Save in
  Caves, Fast Forward, the two pause options, Set Seed, Vanilla Rules and the whole Randomizer. A
  setting the preset doesn't mention is locked to its default. Locked rows say so. Command-line
  options, environment variables and `--rando` don't get past the lock.
- Everything else (video, audio, controls, the timer) stays each player's own.
- In game a **race code** such as `Race 1A2B-3C4D` shows in the corner. It covers the locked settings,
  the mods that loaded, the randomizer's permalink and the version of Moonsprout. Racers with the
  same code play the same game; if one differs, something above does.
- The race can only be started and ended on the start menu, so the locked settings can't change during
  a run. It lasts through restarts until **End Race**, which gives every player their own settings
  back.

A preset can't be raced when a locked setting has a value this version can't use, or when its
randomizer is on without a seed (each player would get another game). Vanilla Rules in a preset works
as always and wins over the preset's other gameplay settings. Without Set Seed each player's cave
layouts are random, as on the GameCube. An online game uses the host's settings instead, and shows no
race code.

The lockout keeps honest racers on the same rules and shows when they are not. It is not an
anti-cheat: the file and the game are on the player's own computer. Pointer Aim and controller layouts
count as controls and are not locked.

## The file

```json
{
  "format": "moonsprout-preset",
  "version": 1,
  "name": "Any% race",
  "app": "1.2.0",
  "settings": { "cheat.pikminLimit": 100, "video.frameRate": "display" }
}
```

`settings` uses the keys and values of `config.json` (SETTINGS.md). Files come from other people, so:

- at most 64 KiB, 512 settings, keys of 64 bytes and text of 512 bytes; only true/false, numbers and
  text; no control or text-direction characters. Anything else is refused as a whole.
- a newer `version` is refused with "Update to use it".
- each value goes through its setting's own type, range and clean-up. One that doesn't fit is left out
  and counted, as are unknown keys and keys presets don't carry; the window says so. Older key names
  still work.
- names are cleaned, shown as plain text, and never used as a path: the file name is made from their
  letters and digits.

## Adding a setting

Nothing to do in most cases. `settings_shareable` and `settings_race_relevant`
(`port/launcher/settings.cpp`) decide from the settings table:

- a **bool, number or choice** is carried. If it is about the player's computer, add it to
  `kPrivate`.
- a **text** setting is not carried, because it could hold a path, a name or an address. If it is safe
  to share, add it to `kText`.
- a race locks every setting that is `Net::Synced` or `Net::Forced`, so a setting that changes the
  simulation is covered once it is marked for netplay. `tests/preset_test.cpp` checks both rules.

The group shown in the window comes from the first part of the key.

## Code

| Piece | Where |
|---|---|
| File format, names, race code (pure) | `port/launcher/preset_core.{hpp,cpp}` |
| Settings to presets and back, the list, the race | `port/launcher/presets.{hpp,cpp}` |
| The window, file drop, `MPPM_TEST_PRESET` test hook | `port/launcher/presets_window.{hpp,cpp}` |
| Which settings; the lock (`race_overlay`, priority 450) | `port/launcher/settings.{hpp,cpp}` |
| Race code pill | `port/launcher/overlay.cpp` (`update_race`), `res/rml/ingame.rcss` |
| Tests | `tests/preset_test.cpp` (CTest label `unit`) |
