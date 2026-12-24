# Bounty Swap

Hunt enemies and send them to the other team, for 1 against 1 or 2 against 2. It is a set of rules on top of
2-Player Battle: maps, captains, sprays and cards are those of Battle.

## Rules

- There are no marbles.
- Wild enemies appear every 40 seconds, as many near one Onion as near the other: Dwarf Red Bulborbs from the
  start, a Yellow Wollywog on each side from the second wave and a Red Bulborb in the middle from the third.
  Only what is missing comes back.
- Carry a beaten enemy to your Onion. You get its Pikmin seeds as usual, and three seconds later a copy
  hatches near the other team's Onion. It stays for 50 seconds.
- A copy leaves no body, so it can't be sent back.
- The enemies that belong to the map count too. A kind that can't be sent safely is replaced by the wild enemy
  of its weight: Red Bulborb from 10 Pikmin, Yellow Wollywog from 5, else Dwarf Red Bulborb.
- At most 6 copies attack a team at once. The rest wait their turn.
- After 6 minutes the team with more Pikmin (field and Onion) wins. When both have as many, the first to get
  ahead within a minute wins; else it is a draw.
- The Battle ways to lose stay: captain down, or no Pikmin left.

A strip at the top shows the Pikmin of each team, the clock, and which enemy is on its way to whom.

## Starting one

- Online: **Multiplayer**, **Host a game**, **Mode** Bounty Swap or Bounty Swap 2 vs 2; or
  `--mode bounty|bounty2v2`.
- In one game: `--vs-stage N --vs-rules bounty [--vs-players 4]`.

## Where it is

| File | What |
|---|---|
| `port/game/vs_bounty.cpp`, `port/include/p2_vs_bounty.h` | the rules, the waves, the send table, the checksum part |
| `port/game/vs_paths.cpp`, `port/include/p2_vs_paths.h` | path lengths between the Onions, shared with Heave |
| `src/` edits marked `PC_ONLY` / `PC_SWITCH` | calls into those: room for the enemies (`baseGameSection.cpp`, `generalEnemyMgr.cpp`), setup (`vsGameSection.cpp`), the tick (`vsGS_Game.cpp`), the delivery (`onyonMgr.cpp`), the marble card (`vsCardMgr.cpp`), the cups (`ogObjVs.cpp`) |
| `port/launcher/heave_strip.*` | the strip, shared with Heave |

## Testing

`tools/net/vs_match_test.py DISC --server MPPM_SERVER --only bounty` (one game) and `--only bounty-online` (two
games and the replay).

| Environment | Effect |
|---|---|
| `MPPM_BOUNTY_TEST=RB-r...` | every ten seconds the next team (R or B; r or b for the biggest it can reach; - for nobody; the last one repeats) beats the wild enemies on its side and carries one home. Prints a line every 5 seconds |
| `MPPM_BOUNTY_TICKS=N` | the clock, in ticks (30 a second) |

Both change the match, so a replay needs them too.
