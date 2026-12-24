# Co-op story

Two players in story mode: player 1 is Olimar, player 2 is Louie (the President once the debt is paid).
This is milestone M6 in [PORT_PLAN.md](PORT_PLAN.md) for two players, on one computer or online.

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

## Online

In **Multiplayer**, choose **Co-op story** as the mode. No setting has to be turned on, and each player uses
player 1's controls on their own computer.

- The story is the host's. When the game starts, the host's save file is sent to player 2, and both games open
  the file select on that copy. Either way only the host's save changes: it follows every save in the game, and
  a backup is made before the first one. Player 2's own save is never read or written.
- Player 1 (the host's seat by default) picks the file, answers the save screens and picks the area.
- Both players see the split screen.
- When player 2 leaves, the host plays on alone and gets the whole screen after about two seconds. When the
  host leaves, the session ends; what was saved stays in the host's save.
- The opening video of a new file is skipped.

## How it works

The split is the game's own player mode `NAVIID_Multiplayer`, which 2-Player Challenge uses.
`port/game/navi/coop.cpp` decides when to use it (`p2_coop_tick`, once per frame before the story state runs).
While it is up `GameSystem::isMultiplayerMode()` is true in story mode too, so the two-viewport and
two-controller paths apply. The hooks in `src/` are `PC_ONLY` or `PC_SWITCH` and do nothing while the setting
is off or player 2 is not there. The API is in `port/include/p2_coop.h`.

Online (`Mode::Story`), every machine runs the same simulation in lockstep from the file select on
([online/M5_3B_LOCKSTEP.md](online/M5_3B_LOCKSTEP.md)):

- `port/game/net/story_online.cpp` puts the host's save on a card of its own (`<data>/net/story-card`,
  emptied for each session) and starts the session there. Sound, rumble and language settings stay each
  player's own. `port/launcher/saves_window.cpp` reads the host's save and copies the card back to it.
- The memory card thread works at its own speed, so the main thread waits for it before it looks at the card
  (`p2_net_card_try_lock`). Loads already finish inside the call that starts them during a session, which is
  why two states start their load last on PC.
- Every tick is 1/30 s, menus included.
- Story sessions are not recorded for replay.

`game.coopStory` changes the simulation, so it is a Synced setting and is part of the checksum when it is on.

## Testing

`MPPM_STORY_COOP` and `MPPM_STORY_COOP_DO` extend the story test (see the top of
`port/game/story/story_test.cpp` and [STORY_MATRIX.md](STORY_MATRIX.md)). Example:

```
MPPM_SKIP_LAUNCHER=1 MPPM_STORY_TEST=area:1 MPPM_STORY_COOP=1 MPPM_STORY_COOP_DO=pause \
    mppm "<disc>" --headless-ticks --cvar game.coopStory=true
```

`tools/net/coop_online_test.py DISC --server MPPM_SERVER` plays online with two games on this computer: three
days from a new file with a save each evening, going on from an existing save, a cave, and player 2 leaving.
Both games have to keep the same checksums and the right save files. It takes about six minutes, as a session
runs at normal speed.

## Not done yet

- Three and four players, online and on one computer.
- Online, each player on a full screen of their own.
- Online, the ending's videos have not been tested. They play at each computer's own speed, so the games may
  go out of step there.
- Weather effects follow only one captain.
