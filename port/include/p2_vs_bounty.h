/* Bounty Swap: a 2-Player Battle without marbles (docs/online/BOUNTY_SWAP.md, M5.4).
 *
 * Wild enemies keep appearing, the same ones on both sides of the map. A team that carries a beaten one to
 * its Onion gets the seeds, and a copy attacks at the other team's Onion for 50 seconds. A team with no
 * Pikmin left loses; after six minutes the team with more Pikmin wins.
 *
 * Rules: port/game/vs_bounty.cpp. Everything here does nothing when p2_vs_bounty() is 0. */
#ifndef P2_VS_BOUNTY_H
#define P2_VS_BOUNTY_H

/* For the launcher's strip (port/launcher/heave_strip.cpp). Read-only; call on the game thread. Returns 0
 * outside a match. */
typedef struct P2BountyHud {
	int seconds;          /* left on the clock */
	int suddenDeath;      /* the clock ran out with as many Pikmin on both sides */
	int pikmin[2];        /* [0] Red, [1] Blue */
	int attackers[2];     /* sent enemies alive at that team's Onion */
	int incoming;         /* the team the next sent enemy hatches at, -1 none */
	const char* enemy;    /* its name */
} P2BountyHud;
#ifdef __cplusplus
extern "C"
#endif
int p2_vs_bounty_hud(P2BountyHud* out);

#ifdef __cplusplus
namespace Game {
struct Pellet;
struct Onyon;
struct EnemyBase;
struct VsGameSection;
namespace VsGame {
struct GameState;
}
} // namespace Game

int p2_vs_bounty(void);          /* 1 while a Battle with these rules runs */
void p2_vs_bounty_register(void); /* with the arena's enemies: room for the wild and the sent ones */
int p2_vs_bounty_heap(int size); /* the enemy heap: bigger for those */
void p2_vs_bounty_reset(void);   /* GameState::clearLoseCauses: a new match */
void p2_vs_bounty_setup(void);   /* postSetupFloatMemory */
void p2_vs_bounty_tick(Game::VsGameSection* section, Game::VsGame::GameState* state); /* GameState::exec, once per tick */
void p2_vs_bounty_delivered(Game::Pellet* carcass, Game::Onyon* onyon);
unsigned p2_vs_bounty_hash(unsigned hash);
/* Tests: a wild enemy alive on that team's side, or null; with `big` the biggest there or in the middle. */
Game::EnemyBase* p2_vs_bounty_wild(int team, bool big);
#endif

#endif /* P2_VS_BOUNTY_H */
