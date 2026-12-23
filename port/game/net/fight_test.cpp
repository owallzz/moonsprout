// 2-Player Battle fight test. Host-only file, built into the game library (not in the matching build).
//
// MPPM_VS_FIGHT_TEST=1 with --vs-stage: two seconds into the first match, every red and blue Pikmin on
// the field is set free next to one of the other team, away from the captains' whistles. The log then
// says how long each fight lasted and how it ended:
//
//   mppm: fight: 25 pairs
//   mppm: fight: t=120 red=25 blue=25 fighting=50
//   mppm: fight: over ticks=212 killed=1
//
// MPPM_VS_END_TEST=<ticks> ends every match after that many ticks: the red side wins, as if it had
// brought the blue marble home. A 2-player Challenge course runs out of time instead. For testing what
// comes after a match.
//
// tools/net/vs_match_test.py uses both. They change the match, so its checksums match no other run,
// and online every player needs the same values.
#include "Game/GameSystem.h"
#include "Game/MapMgr.h"
#include "Game/Navi.h"
#include "Game/Piki.h"
#include "Game/PikiMgr.h"
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "PikiAI.h"
#include "p2_host.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace {

const int kStartTicks = 60;
const int kMaxPairs   = 50;

// The Pikmin of each side, and for each red one the fight it is in: they change opponents as they go.
struct Pair {
	Game::Piki* piki[2];
	Game::Piki* rival;
	int since;
};

Pair sPairs[kMaxPairs];
int sPairCount = 0;
int sTicks     = 0;
bool sPlaced   = false;

void place()
{
	Game::Piki* team[2][kMaxPairs];
	int count[2] = { 0, 0 };
	Iterator<Game::Piki> it(Game::pikiMgr);
	CI_LOOP(it)
	{
		Game::Piki* piki = *it;
		const int kind   = piki->getKind();
		const int side   = kind == Game::Red ? 0 : (kind == Game::Blue ? 1 : -1);
		if (side >= 0 && piki->isAlive() && count[side] < kMaxPairs) team[side][count[side]++] = piki;
	}
	sPairCount = count[0] < count[1] ? count[0] : count[1];

	const Vector3f home = Game::naviMgr->getAt(0)->getPosition();
	for (int i = 0; i < sPairCount; i++) {
		// A ring around the red captain, wide enough that one pair does not reach the next.
		const f32 angle = 6.2831853f * (f32)i / (f32)sPairCount;
		for (int side = 0; side < 2; side++) {
			const f32 radius = 100.0f + 15.0f * (f32)side;
			Vector3f pos(home.x + radius * sinf(angle), home.y, home.z + radius * cosf(angle));
			pos.y            = Game::mapMgr->getMinY(pos);
			Game::Piki* piki = team[side][i];
			piki->mBrain->start(PikiAI::ACT_Free, nullptr);
			piki->setPosition(pos, false);
			sPairs[i].piki[side] = piki;
		}
		sPairs[i].rival = nullptr;
	}
	printf("mppm: fight: %d pairs\n", sPairCount);
}

} // namespace

static void end_test_tick()
{
	static const char* const sEnv = getenv("MPPM_VS_END_TEST");
	static const int sAfter       = sEnv != nullptr ? atoi(sEnv) : 0;
	static int sPlayed            = 0;
	if (sAfter <= 0 || !p2_net_session_active() || Game::gameSystem == nullptr || !Game::gameSystem->isMultiplayerMode()) return;
	if (!Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive)) {
		sPlayed = 0;
		return;
	}
	if (++sPlayed != sAfter) return;
	Game::VsGameSection* section = (Game::VsGameSection*)Game::gameSystem->getSection();
	const bool battle            = Game::gameSystem->isVersusMode();
	if (battle) {
		section->mCurrentState->onBattleFinished(section, 0, false);
	} else {
		section->mTimeLimit = 0.01f;
	}
	printf("mppm: fight: match on stage %d ended by MPPM_VS_END_TEST\n", battle ? section->mVsStageNum : section->mChallengeStageNum);
	fflush(stdout);
}

void p2_net_fight_test_tick()
{
	end_test_tick();
	static const bool sOn = getenv("MPPM_VS_FIGHT_TEST") != nullptr;
	if (!sOn || !p2_net_session_active() || Game::gameSystem == nullptr || !Game::gameSystem->isVersusMode() || Game::pikiMgr == nullptr
	    || Game::naviMgr == nullptr || Game::mapMgr == nullptr) {
		return;
	}
	if (!sPlaced) {
		if (!Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive) || Game::gameSystem->paused()) return;
		if (++sTicks < kStartTicks) return;
		sPlaced = true;
		sTicks  = 0;
		place();
	}
	sTicks++;

	int alive[2] = { 0, 0 };
	int fighting = 0;
	for (int i = 0; i < sPairCount; i++) {
		Pair& pair            = sPairs[i];
		Game::Piki* const red = pair.piki[0];
		Game::Piki* rival     = red != nullptr && red->isAlive() ? red->getVsBattlePiki() : nullptr;
		if (rival != pair.rival) {
			if (pair.rival != nullptr) {
				const bool killed = !red->isAlive() || !pair.rival->isAlive();
				printf("mppm: fight: over ticks=%d killed=%d\n", sTicks - pair.since, killed ? 1 : 0);
			}
			pair.rival = rival;
			pair.since = sTicks;
		}
		for (int side = 0; side < 2; side++) {
			Game::Piki* piki = pair.piki[side];
			if (piki == nullptr) continue;
			if (!piki->isAlive()) { // the object is reused for the next Pikmin: forget it
				pair.piki[side] = nullptr;
				continue;
			}
			alive[side]++;
			if (piki->getVsBattlePiki() != nullptr) fighting++;
		}
	}
	if (sTicks % 30 == 0) {
		printf("mppm: fight: t=%d red=%d blue=%d fighting=%d\n", sTicks, alive[0], alive[1], fighting);
		fflush(stdout);
	}
}
