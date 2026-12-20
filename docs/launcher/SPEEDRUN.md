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
