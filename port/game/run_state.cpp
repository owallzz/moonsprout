// The story state the launcher's speedrun timer follows (port/launcher/speedrun_core.hpp). Built
// with the game (CMakeLists.txt: port/game/*) so it can read game structures; read-only but for the
// set-seed hook p2_game_cave_seed below, and only in the PC build, so the matching build is
// untouched. Same section lookup as menu_query.cpp.

#include "GameFlow.h"
#include "RootMenuSection.h"
#include "System.h"
#include "Game/GameSystem.h"
#include "Game/SingleGame.h"
#include "Game/SingleGameSection.h"
#include "Game/TimeMgr.h"
#include "Game/gamePlayData.h"

#include "p2_host.h"
#include "p2_net.h"
#include "p2_vtable.h"

#include <cstdio>

P2_VTABLE(_ZTVN4Game17SingleGameSectionE, "??_7SingleGameSection@Game@@6B@")

extern "C" void p2_game_run_state(P2RunState* out)
{
	out->story    = 0;
	out->state    = -1;
	out->day      = -1;
	out->floor    = -1;
	out->debtPaid = 0;

	if (sys == nullptr || sys->mGameFlow == nullptr || sys->mGameFlow->mSection == nullptr) {
		return;
	}
	Section* root    = sys->mGameFlow->mSection;
	Section* current = root->getCurrentSection();
	if (current == nullptr || current == root
	    || *reinterpret_cast<void* const*>(current) != P2_VPTR(_ZTVN4Game17SingleGameSectionE)) {
		return;
	}
	Game::SingleGameSection* section = static_cast<Game::SingleGameSection*>(current);
	out->story                       = 1;
	if (Game::SingleGame::State* state = section->getCurrState()) {
		out->state = state->getCurrStateID();
	}
	if (Game::gameSystem != nullptr && Game::gameSystem->mTimeMgr != nullptr) {
		out->day = static_cast<int>(Game::gameSystem->mTimeMgr->mDayCount);
	}
	if (out->state == Game::SingleGame::SGS_Cave) {
		out->floor = section->getCurrFloor();
	}
	if (Game::playData != nullptr) {
		out->debtPaid = Game::playData->isStoryFlag(Game::STORY_DebtPaid) ? 1 : 0;
	}
}

// Set seed (docs/launcher/SPEEDRUN.md): runs on the thread that generates the sublevel (the DVD
// thread, inside the load), right before createRandomMap. Without a seed, in another mode or online,
// it puts that thread back on its usual stream, so nothing changes; the call after createRandomMap
// (caveFile nullptr) does the same, so the seeded stream covers the generation only.
extern "C" void p2_game_cave_seed(const char* caveFile, int floor)
{
	unsigned int seed = 0;
	const bool story  = Game::gameSystem != nullptr && Game::gameSystem->isStoryMode();
	if (story && !p2_net_active() && caveFile != nullptr && p2_host_cave_seed(caveFile, floor, &seed)) {
		std::fprintf(stderr, "speedrun: set seed: %s sublevel %d seed 0x%08X\n", caveFile, floor + 1, seed);
		p2_rng_seed_thread(1, seed);
	} else {
		p2_rng_seed_thread(0, 0);
	}
}
