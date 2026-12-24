/* Heave: a 2-Player Battle played over one big yellow marble (docs/ONLINE_MULTIPLAYER.md, M5.4).
 *
 * The marble starts halfway between the two Onions. Every Pikmin of either team can hold it; the team
 * with more carry power on it pulls it home, faster the bigger its lead. Bringing it home wins a round,
 * two rounds win the match. After five minutes the team with more rounds wins, else the one whose Onion
 * the marble is nearer to; with the marble in the middle, play goes on until it leaves the middle (a minute at most, then a draw).
 *
 * Rules: port/game/vs_heave.cpp. Everything here is stock when p2_vs_heave() is 0. */
#ifndef P2_VS_HEAVE_H
#define P2_VS_HEAVE_H

#include <stdint.h>

/* What the match looks like now, for the launcher's strip at the top of the screen
 * (port/launcher/heave_strip.cpp). Read-only; call on the game thread. Returns 0 outside a match. */
typedef struct P2HeaveHud {
	int seconds;     /* left on the clock */
	int suddenDeath; /* the clock ran out with the marble in the middle */
	int rounds[2];   /* won: [0] Red, [1] Blue */
	int power[2];    /* carry power on the marble */
	float tug;       /* 1 = at the Red Onion, 0 = halfway, -1 = at the Blue Onion */
	int waiting;     /* the marble is not on the field: it comes back in a moment */
} P2HeaveHud;
#ifdef __cplusplus
extern "C"
#endif
int p2_vs_heave_hud(P2HeaveHud* out);

#ifdef __cplusplus
namespace Game {
struct Pellet;
struct Onyon;
struct Piki;
struct VsGameSection;
namespace VsGame {
struct GameState;
}
} // namespace Game
struct Vec;

int p2_vs_heave(void);       /* 1 while a Battle with these rules runs */
/* Some arenas give an enemy a yellow marble to drop. Only Battle is played for those: empties the code. */
void p2_vs_no_marbles(short& itemCode);
int p2_vs_win_marbles(void); /* yellow marbles that win a match: 4, in Heave 2 */
int p2_vs_cups(void);        /* places for them at the top of the screen: the same, in Bounty Swap 0 */
void p2_vs_heave_reset(void);                       /* GameState::clearLoseCauses: a new match */
int p2_vs_heave_setup(Game::VsGameSection* section); /* postSetupFloatMemory: 1 = placed the big marble, no others */
/* GameState::exec, once per tick while the match runs: the clock, the next round, the end. */
void p2_vs_heave_tick(Game::VsGameSection* section, Game::VsGame::GameState* state);
int p2_vs_heave_marble(Game::Pellet* pellet);       /* 1 when it is the big marble */
/* 1 for a Pikmin with its hands on the marble. Rival Pikmin leave it alone, so that weight decides; sprays,
 * cards, captains and enemies still get it off. */
int p2_vs_heave_holding(Game::Piki* piki);
Game::Onyon* p2_vs_heave_goal(Game::Pellet* pellet); /* where it is being pulled */
int p2_vs_heave_turned(Game::Pellet* pellet, Game::Onyon* goal); /* 1 = the other team pulls harder now */
float p2_vs_heave_speed(float slowest, float fastest);
float p2_vs_heave_radius(Game::Pellet* pellet);       /* of the first ring of carriers */
void p2_vs_heave_slot(Game::Pellet* pellet, int slot, float* radius, float* angle); /* carriers stand in rings around it */
void p2_vs_heave_draw(Game::Pellet* pellet);        /* entryShape, after the model's matrix is set: drawn big */
unsigned p2_vs_heave_hash(unsigned hash);           /* the state above, for the checksum */
#endif

#endif /* P2_VS_HEAVE_H */
