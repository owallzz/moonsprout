# Co-op story

Two players in story mode: player 1 is Olimar, player 2 is Louie (the President once the debt is paid).
This is the local half of milestone M6 in [PORT_PLAN.md](PORT_PLAN.md).

Turn on **Settings > Gameplay > Story > Two-Player Story** (`game.coopStory`, off by default) and connect a
second controller. The screen splits as soon as both captains can be played, and goes back to one player
about two seconds after player 2's controller disconnects. It uses the normal story save.

## How it plays

- Player 1 has the top half and player 2 the bottom half. Each half shows that player's health and squad.
  Sprays, the sun meter, the day or sublevel and the treasure sensor are shared; the sensor follows
  whichever captain is closer to a treasure.
- Neither player switches captains with Y. The scenes that teach switching are skipped.
- A cutscene plays on the whole screen, from the captain nearest to it, then the screen splits again.
- Either player can pause. A menu (pause, Onion, ship, cave entrance, hole or geyser) belongs to the player
  who opened it.
- Entering a cave takes the squad of the player who enters. The other squad comes too when its captain is
  within 250 units of the entrance; otherwise it goes home, as Pikmin left on the surface always do.
- When one captain is knocked out, the other gets the whole screen and keeps their own controller.
- The day ends for both players together.

## How it works

The split is the game's own player mode `NAVIID_Multiplayer`, which 2-Player Challenge uses.
`port/game/navi/coop.cpp` decides when to use it (`p2_coop_tick`, once per frame before the story state runs).
While it is up `GameSystem::isMultiplayerMode()` is true in story mode too, so the two-viewport and
two-controller paths apply. The hooks in `src/` are `PC_ONLY` or `PC_SWITCH` and do nothing while the setting
is off or player 2 is not there. The API is in `port/include/p2_coop.h`.

`game.coopStory` changes the simulation, so it is a Synced setting and is part of the checksum when it is on.

## Testing

`MPPM_STORY_COOP` and `MPPM_STORY_COOP_DO` extend the story test (see the top of
`port/game/story/story_test.cpp` and [STORY_MATRIX.md](STORY_MATRIX.md)). Example:

```
MPPM_SKIP_LAUNCHER=1 MPPM_STORY_TEST=area:1 MPPM_STORY_COOP=1 MPPM_STORY_COOP_DO=pause \
    mppm "<disc>" --headless-ticks --cvar game.coopStory=true
```

## Not done yet

- Online co-op story: the host's save, movie and day-change barriers, day speed in the session.
- Three and four players.
- Weather effects follow only one captain.
