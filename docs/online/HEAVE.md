# Heave

A tug of war over one huge marble, for 1 against 1 or 2 against 2. It is a set of rules on top of 2-Player
Battle: maps, captains, sprays and cards are those of Battle.

## Rules

- One big yellow marble lies in the middle of the map. There are no home marbles.
- Both teams can hold the marble at once. It goes to the Onion of the team with more carry power on it. A tie
  holds it still, and one Pikmin is enough to pull when nobody else does. A bigger lead pulls faster.
- Pikmin on the marble are not attacked by rival Pikmin. Sprays, cards, captains and enemies still get them off.
- Bringing it home wins a round, and a new marble comes three seconds later. Two rounds win the match.
- The clock is 5 minutes. Then the team with more rounds wins. When the rounds are even, the team whose side
  the marble is on wins. With the marble in the middle it is sudden death: the middle shrinks for a minute,
  and leaving it wins. A marble that never moved is a draw.
- The Battle ways to lose stay: captain down, or no Pikmin left.

A strip at the top shows the rounds, the clock, the carry power of each team and where the marble is between
the Onions. "The middle" and the bar are measured along the paths Pikmin carry it, not in a straight line.

## Starting one

- Online: **Multiplayer**, **Host a game**, **Mode** Heave or Heave 2 vs 2; or `--mode heave|heave2v2`.
- In one game: `--vs-stage N --vs-rules heave [--vs-players 4]`.

## Where it is

| File | What |
|---|---|
| `port/game/vs_heave.cpp`, `port/include/p2_vs_heave.h` | the rules, the marble, the measuring, the checksum part |
| `src/` edits marked `PC_ONLY` / `PC_SWITCH` | calls into those: setup and win count (`vsGameSection.cpp`), the tick (`vsGS_Game.cpp`), goal, size and carry slots (`pelletMgr.cpp`), turning around (`aiPrimitives.cpp`), fights (`piki.cpp`), the marble card (`vsCardMgr.cpp`), the result cups (`ogObjVs.cpp`) |
| `port/launcher/heave_strip.*` | the strip |
| `rules` in `SessionConfig` | which rules a match uses, in LOBBY and START and in the recording ([M5_3B_LOCKSTEP.md](M5_3B_LOCKSTEP.md)) |

## Testing

`tools/net/vs_match_test.py DISC --server MPPM_SERVER --only heave` (one game) and `--only heave-online` (two
games and the replay).

| Environment | Effect |
|---|---|
| `MPPM_HEAVE_TEST=R:B+R:B;R:B;...` | in round n, put R Red and B Blue Pikmin (and the captains) at the marble and let them carry; the part after `+` goes 5 seconds later. Prints a line every 5 seconds |
| `MPPM_HEAVE_TICKS=N` | the clock, in ticks (30 a second) |

Both change the match, so a replay needs them too.
