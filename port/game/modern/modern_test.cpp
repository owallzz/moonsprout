// Scripted checks of the Modern Controls, on top of the story smoke test (docs/STORY_MATRIX.md).
// Host-only file, built into the game library (not in the matching build).
//
//   MPPM_STORY_TEST=area:0 MPPM_MODERN_TEST=<check> mppm --headless-ticks [--cvar game.fastPluck=true] ...
//
//   pluck:hold   eight sprouts around the captain, A held down
//   pluck:tap    the same, A tapped four times a second
//
// A check sets its scene up once the captain can move, plays pad input, and ends the run with
// `mppm: modern: RESULT <check> <setting on or off> PASS|FAIL <what happened>`: PASS when the
// setting, on or off, did what it should. Exit code 0 or 10, as the story test.

#include "Game/Entities/ItemPikihead.h"
#include "Game/GameSystem.h"
#include "Game/MapMgr.h"
#include "Game/MoviePlayer.h"
#include "Game/Navi.h"
#include "Game/NaviState.h"
#include "Game/Piki.h"
#include "Game/PikiMgr.h"
#include "Iterator.h"
#include "PikiAI.h"
#include "Dolphin/pad.h"
#include "p2_host.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

const char* sCheck = nullptr;
long sTick         = -1; // pad reads since the scene was set up
long sSettle       = 0;  // reads in a row the captain could move

[[noreturn]] void result(bool on, bool pass, const char* fmt, ...)
{
	char detail[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(detail, sizeof(detail), fmt, ap);
	va_end(ap);
	printf("mppm: modern: RESULT %s %s %s %s\n", sCheck, on ? "on" : "off", pass ? "PASS" : "FAIL", detail);
	fflush(stdout);
	fflush(stderr);
	_Exit(pass ? 0 : 10);
}

Game::Navi* captain() { return Game::naviMgr != nullptr ? Game::naviMgr->getAt(0) : nullptr; }

void put_on_floor(Vector3f& pos) { pos.y = Game::mapMgr->getMinY(pos); }

void press(PADStatus* st, int buttons)
{
	st[0].err = PAD_ERR_NONE;
	st[0].button |= buttons;
}

// ---- pluck ---------------------------------------------------------------------------------------

constexpr int kSprouts = 8;

int sprouts_left()
{
	int n = 0;
	Iterator<Game::ItemPikihead::Item> it(Game::ItemPikihead::mgr);
	CI_LOOP(it) n++;
	return n;
}

void check_pluck(PADStatus* st, bool hold)
{
	static int sBefore = 0;
	Game::Navi* navi   = captain();
	const bool on      = gP2Config.fastPluck != 0;
	if (sTick == 0) {
		sBefore = sprouts_left();
		for (int i = 0; i < kSprouts; i++) {
			Game::ItemPikihead::Item* sprout = static_cast<Game::ItemPikihead::Item*>(Game::ItemPikihead::mgr->birth());
			if (sprout == nullptr) result(on, false, "no sprout made (%d Pikmin and %d sprouts out)", Game::pikiMgr->mActiveCount, sBefore + i);
			Vector3f still(0.0f);
			Game::ItemPikihead::InitArg arg(Game::Red, still);
			arg.mIsAlreadyBuried = true;
			arg.mHeadType        = Game::Leaf;
			arg.mAutopluckTimer  = -1.0f;
			sprout->init(&arg);
			const float angle = 6.2831853f * (float)i / (float)kSprouts;
			Vector3f pos      = navi->getPosition();
			pos.x += 22.0f * sinf(angle);
			pos.z += 22.0f * cosf(angle);
			put_on_floor(pos);
			sprout->setPosition(pos, false);
		}
		return;
	}
	if (sTick < 90) return; // let them settle
	const int pulled = sBefore + kSprouts - sprouts_left();
	const long ticks = sTick - 90;
	if (hold || ticks % 8 < 3) press(st, PAD_BUTTON_A);
	const long limit = 900;
	if (pulled < kSprouts && ticks < limit) return;
	if (hold) {
		// The original pulls one and waits for A to be let go.
		result(on, on ? pulled == kSprouts : pulled < kSprouts, "%d of %d pulled in %ld ticks", pulled, kSprouts, ticks);
	}
	// Measured: 184 ticks for the eight in the original, 111 with the setting.
	result(on, pulled == kSprouts && (on ? ticks < 140 : ticks > 160), "%d of %d pulled in %ld ticks", pulled, kSprouts, ticks);
}

} // namespace

extern "C" int p2_modern_test_pad(PADStatus* st)
{
	static bool sParsed = false;
	if (!sParsed) {
		sParsed = true;
		sCheck  = getenv("MPPM_MODERN_TEST");
		if (sCheck != nullptr && *sCheck == '\0') sCheck = nullptr;
	}
	if (sCheck == nullptr) return 0;
	if (sTick < 0) {
		Game::Navi* navi = captain();
		const bool ready = navi != nullptr && navi->isAlive() && navi->mController1 != nullptr && navi->getStateID() == Game::NSID_Walk
		                && Game::moviePlayer != nullptr && Game::moviePlayer->mDemoState == Game::DEMOSTATE_Inactive;
		sSettle = ready ? sSettle + 1 : 0;
		if (sSettle < 30) return 0;
		Game::pikiMgr->forceEnterPikmins(false); // the area starts with a full field: back in the Onions
	}
	sTick++;
	if (strcmp(sCheck, "pluck:hold") == 0) {
		check_pluck(st, true);
	} else if (strcmp(sCheck, "pluck:tap") == 0) {
		check_pluck(st, false);
	} else {
		fprintf(stderr, "mppm: modern: bad MPPM_MODERN_TEST '%s'; ignored\n", sCheck);
		sCheck = nullptr;
		return 0;
	}
	return 1;
}
