// The story state the launcher's speedrun timer follows (port/launcher/speedrun_core.hpp). Built
// with the game (CMakeLists.txt: port/game/*) so it can read game structures; read-only, and only
// in the PC build, so the matching build is untouched. Same section lookup as menu_query.cpp.

#include "GameFlow.h"
#include "RootMenuSection.h"
#include "System.h"
#include "Game/GameSystem.h"
#include "Game/SingleGame.h"
#include "Game/SingleGameSection.h"
#include "Game/TimeMgr.h"
#include "Game/gamePlayData.h"

#include "p2_host.h"
#include "p2_vtable.h"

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
