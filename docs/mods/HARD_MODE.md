# Hard Mode

A mod that comes with Moonsprout, off by default. Turn it on in the start menu under **Mods**.

| What | Change |
|---|---|
| Health of hostile enemies and bosses | × 1.5 |
| Attack damage to captains | × 2 (most attacks: 20 instead of 10, of a captain's 100 health) |

It is only a `mod.json` (`port/launcher/res/mods/hard-mode/`): the numbers come from the player's own disc
([README 5a](README.md)). To make your own version, copy the folder into your mods folder under another id
(and change `id` to match) and edit the multipliers.

Covered besides the common values (group 2: `fp00`, `fp24`), because the game takes these bosses' health from
a second number (group 3): Empress Bulblax in Hole of Beasts (`fp11`), Burrowing Snagret in White Flower
Garden (`fp31`), the blind bloyster (`fp12`) and the large Emperor Bulblax (`fp16`).

Not changed:

- What is not a hostile creature but uses the same files: Pellet Posies, Candypop Buds, eggs, plants, fire,
  gas and electric vents, bomb-rocks, falling rocks, honeywisps, flint beetles, and harmless creatures.
  Bomb-rocks matter most: their health is the fuse, and players use them too.
- The Titan Dweevil's four weapons. Their health is a fixed number in the game's code. Its body is changed.
- Pikmin. Enemies kill them outright (eaten, crushed, burned), so there is no damage number to raise.
- Regeneration and the shares of health at which bosses change behaviour scale with health by themselves.

It applies in every mode. In Challenge Mode the timers stay the same, so caves are tighter, and scores go in
the same table. In 2-Player Battle both players face the same enemies. Online, both players need it on.
