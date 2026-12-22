// Scripted checks of the Modern Controls, on top of the story smoke test (docs/STORY_MATRIX.md).
// Host-only file, built into the game library (not in the matching build).
//
//   MPPM_STORY_TEST=area:0 MPPM_MODERN_TEST=<check> mppm --headless-ticks [--cvar game.fastPluck=true] ...
//
//   pluck:hold   eight sprouts around the captain, A held down
//   pluck:tap    the same, A tapped four times a second
//   water:follow the captain walks into the water with Reds and Blues in the group
//   water:throw  Reds thrown from the shore into the water; water:throwblue the same with Blues
//   chain        a Pikmin with one pellet at hand and another out of its usual reach
//   swarm        the swarm button held with the cursor 90 units off; swarm:host with the button from
//                the host side (needs MPPM_MODERN_BUTTONS=1)
//   lock         locks on to a pellet, walks, charges with twenty Reds
//
// A check sets its scene up once the captain can move, plays pad input, and ends the run with
// `mppm: modern: RESULT <check> <setting on or off> PASS|FAIL <what happened>`: PASS when the
// setting, on or off, did what it should. Exit code 0 or 10, as the story test.

#include "Game/Entities/ItemPikihead.h"
#include "Game/Entities/ItemOnyon.h"
#include "Game/Entities/PelletNumber.h"
#include "Game/GameSystem.h"
#include "Game/MapMgr.h"
#include "Game/MoviePlayer.h"
#include "Game/Navi.h"
#include "Game/NaviState.h"
#include "Game/Piki.h"
#include "Game/PikiMgr.h"
#include "Game/pelletMgr.h"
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

// ---- Pikmin and water ----------------------------------------------------------------------------

Game::Piki* make_piki(int kind, Vector3f pos, Game::Navi* navi)
{
	Game::PikiMgr::mBirthMode = Game::PikiMgr::PSM_Force;
	Game::Piki* piki          = Game::pikiMgr->birth();
	Game::PikiMgr::mBirthMode = Game::PikiMgr::PSM_Normal;
	if (piki == nullptr) return nullptr;
	Game::PikiInitArg arg(-1);
	piki->init(&arg);
	piki->changeShape(kind);
	piki->changeHappa(Game::Leaf);
	put_on_floor(pos);
	piki->setPosition(pos, false);
	if (navi != nullptr) {
		piki->mNavi = navi;
		p2_piki_set_owner(piki, navi);
		PikiAI::ActFormationInitArg formation(navi);
		piki->mBrain->start(PikiAI::ACT_Formation, &formation);
	} else {
		piki->mBrain->start(PikiAI::ACT_Free, nullptr);
	}
	return piki;
}

constexpr int kGroup = 10;
Game::Piki* sPikis[2 * kGroup];
bool sWet[2 * kGroup];

// Ten in two rows, `dx`, `dz` the direction from the captain.
void make_group(Game::Navi* navi, int kind, int first, float dx = 1.0f, float dz = 0.0f)
{
	for (int i = 0; i < kGroup; i++) {
		Vector3f pos = navi->getPosition();
		const float along = 15.0f + 6.0f * (float)(i % 5), across = i < 5 ? -4.0f : 4.0f;
		pos.x += dx * along + dz * across;
		pos.z += dz * along - dx * across;
		sPikis[first + i] = make_piki(kind, pos, navi);
	}
}

// Counts the ones of a group that have ever been in water since the scene was set up.
int count_wet(int first)
{
	int n = 0;
	for (int i = first; i < first + kGroup; i++) {
		if (sPikis[i] != nullptr && (sPikis[i]->mWaterBox != nullptr || !sPikis[i]->isAlive())) sWet[i] = true;
		n += sWet[i] ? 1 : 0;
	}
	return n;
}

// A shore near the captain: a dry point with water `reach` units away in direction (dx, dz), and dry
// ground around it.
bool find_shore(Game::Navi* navi, float reach, Vector3f& shore, float& dx, float& dz)
{
	const Vector3f from = navi->getPosition();
	for (float r = 0.0f; r < 6000.0f; r += 60.0f) {
		const int steps = 8 + (int)(r / 60.0f) * 6;
		for (int i = 0; i < steps; i++) {
			const float a = 6.2831853f * (float)i / (float)steps;
			Vector3f p(from.x + r * sinf(a), from.y, from.z + r * cosf(a));
			p.y = p2_modern_floor(p.x, p.y, p.z);
			if (p.y < -1000.0f || p2_modern_floor_in_water(p.x, p.y, p.z)) continue;
			for (int d = 0; d < 8; d++) {
				const float b = 0.78539816f * (float)d;
				dx            = sinf(b);
				dz            = cosf(b);
				bool good     = true;
				for (float w = reach; good && w <= reach + 60.0f; w += 20.0f) good = p2_modern_floor_in_water(p.x + dx * w, p.y, p.z + dz * w);
				for (float w = 20.0f; good && w <= 60.0f; w += 20.0f) {
					const float y = p2_modern_floor(p.x - dx * w, p.y, p.z - dz * w);
					good          = fabsf(y - p.y) < 10.0f && !p2_modern_floor_in_water(p.x - dx * w, p.y, p.z - dz * w);
				}
				for (float w = 20.0f; good && w <= reach; w += 20.0f) good = fabsf(p2_modern_floor(p.x + dx * w, p.y, p.z + dz * w) - p.y) < 60.0f;
				if (good) {
					shore = p;
					return true;
				}
			}
		}
	}
	return false;
}

// follow: the captain walks into the water with ten Reds and ten Blues in the group.
// throw:  from the shore, Reds are thrown at a point in the water. throwblue: the same with Blues.
void check_water(PADStatus* st, const char* what)
{
	static Vector3f sShore;
	static float sDx, sDz;
	Game::Navi* navi  = captain();
	const bool on     = gP2Config.bluesOnlyInWater != 0;
	const bool follow = strcmp(what, "follow") == 0;
	const bool blue   = strcmp(what, "throwblue") == 0;
	if (sTick == 0) {
		if (!find_shore(navi, 60.0f, sShore, sDx, sDz)) result(on, false, "no shore found");
		navi->setPosition(sShore, false);
		return;
	}
	if (sTick == 5) {
		make_group(navi, blue ? Game::Blue : Game::Red, 0, -sDx, -sDz); // on the dry side
		if (follow) make_group(navi, Game::Blue, kGroup, -sDx, -sDz);
	}
	if (sTick < 60) return;
	const int wet = count_wet(0);
	const long t  = sTick - 60;
	if (follow) {
		// A step at a time, as the stick depends on the camera.
		const float w = t < 60 ? 2.0f * (float)t : 120.0f;
		Vector3f pos(sShore.x + sDx * w, sShore.y, sShore.z + sDz * w);
		pos.y = p2_modern_floor(pos.x, sShore.y, pos.z);
		navi->setPosition(pos, false);
		const int blues = count_wet(kGroup);
		if (t < 400) return;
		result(on, (on ? wet == 0 : wet > 0) && blues > 0, "%d of %d Reds and %d of %d Blues went into the water", wet, kGroup, blues, kGroup);
	}
	navi->mWhistle->mNaviOffsetVec = Vector3f(sDx * 80.0f, 0.0f, sDz * 80.0f);
	navi->mFaceDir                 = atan2f(sDx, sDz);
	if (t % 40 < 10) press(st, PAD_BUTTON_A);
	if (t < 500) return;
	const bool stays = on && !blue;
	result(on, stays ? wet == 0 : wet > 0, "%d of %d %s landed in the water", wet, kGroup, blue ? "Blues" : "Reds");
}

// ---- task chaining -------------------------------------------------------------------------------

Game::Pellet* make_pellet(int size, Vector3f pos)
{
	Game::PelletNumberInitArg arg(size, PELCOLOR_RED);
	Game::Pellet* pellet = Game::pelletMgr->birth(&arg);
	if (pellet == nullptr) return nullptr;
	put_on_floor(pos);
	pos.y += 10.0f;
	pellet->setPosition(pos, false);
	return pellet;
}

// One Red next to a pellet, a second one farther from the Onion than the Pikmin looks by itself.
void check_chain()
{
	static Game::Pellet* sFar;
	static Vector3f sFarPos;
	const bool on = gP2Config.taskChaining != 0;
	if (sTick == 0) {
		Game::Onyon* onyon = Game::ItemOnyon::mgr->getOnyon(Game::Red);
		if (onyon == nullptr) result(on, false, "no red Onion");
		const Vector3f goal = onyon->getGoalPos();
		// Two directions with level ground, a quarter turn or more apart.
		float dirs[2];
		int found = 0;
		for (int i = 0; i < 16 && found < 2; i++) {
			const float a = 6.2831853f * (float)i / 16.0f;
			if (found == 1 && a - dirs[0] < 1.5f) continue;
			bool level = true;
			for (float r = 40.0f; level && r <= 200.0f; r += 20.0f) level = fabsf(p2_modern_floor(goal.x + r * sinf(a), goal.y, goal.z + r * cosf(a)) - goal.y) < 25.0f;
			if (level) dirs[found++] = a;
		}
		if (found < 2) result(on, false, "no level ground by the Onion");
		Vector3f near(goal.x + 100.0f * sinf(dirs[0]), goal.y, goal.z + 100.0f * cosf(dirs[0]));
		sFarPos = Vector3f(goal.x + 180.0f * sinf(dirs[1]), goal.y, goal.z + 180.0f * cosf(dirs[1]));
		if (make_pellet(PELLET_NUMBER_ONE, near) == nullptr) result(on, false, "no pellet made");
		sFar = make_pellet(PELLET_NUMBER_ONE, sFarPos);
		if (sFar == nullptr) result(on, false, "no pellet made");
		near.x += 20.0f;
		make_piki(Game::Red, near, nullptr);
		return;
	}
	static long sMoved = -1;
	if (sMoved < 0 && sTick > 60) {
		const Vector3f pos = sFar->getPosition();
		const float dx = pos.x - sFarPos.x, dz = pos.z - sFarPos.z;
		if (!sFar->isAlive() || dx * dx + dz * dz > 900.0f) sMoved = sTick;
	}
	if (sMoved >= 0 || sTick >= 1500) {
		result(on, on == (sMoved >= 0), "the far pellet %s (tick %ld)", sMoved >= 0 ? "was picked up" : "stayed where it was", sTick);
	}
}

// ---- swarm, lock-on ------------------------------------------------------------------------------

int count_formed(Game::Navi* navi)
{
	int n = 0;
	Iterator<Game::Piki> it(Game::pikiMgr);
	CI_LOOP(it)
	{
		Game::Piki* piki = *it;
		if (piki->isAlive() && piki->mNavi == navi && piki->getCurrActionID() == PikiAI::ACT_Formation) n++;
	}
	return n;
}

// `host`: the button comes from the host side (MPPM_MODERN_BUTTONS=1), not from here.
void check_swarm(PADStatus* st, bool host)
{
	Game::Navi* navi = captain();
	const bool on    = gP2Config.swarmToCursor != 0;
	if (sTick == 0) make_group(navi, Game::Red, 0);
	if (sTick < 60) return;
	navi->mWhistle->mNaviOffsetVec = Vector3f(90.0f, 0.0f, 0.0f);
	if (!host) st[0].button |= P2_PAD_SWARM;
	if (sTick < 240) return;
	float sum             = 0.0f;
	const Vector3f cursor = navi->mWhistle->getPosition();
	for (int i = 0; i < kGroup; i++) {
		const Vector3f pos = sPikis[i]->getPosition();
		sum += sqrtf((pos.x - cursor.x) * (pos.x - cursor.x) + (pos.z - cursor.z) * (pos.z - cursor.z));
	}
	const float mean = sum / (float)kGroup;
	result(on, on ? mean < 45.0f : mean > 60.0f, "the group is %.0f units from the cursor on average, the captain 90", mean);
}

// Locks on to a pellet that takes 5 to 10 carriers, walks, and charges with twenty Reds.
void check_lock(PADStatus* st)
{
	static Game::Pellet* sPellet;
	static bool sHeld    = true;
	static Vector3f sFrom;
	static float sWalked = 0.0f;
	Game::Navi* navi     = captain();
	const bool on        = gP2Config.lockOn != 0;
	if (sTick == 0) {
		Vector3f pos = navi->getPosition();
		pos.x += 45.0f;
		sPellet = make_pellet(PELLET_NUMBER_FIVE, pos);
		if (sPellet == nullptr) result(on, false, "no pellet made");
		make_group(navi, Game::Red, 0);
		make_group(navi, Game::Red, kGroup);
		return;
	}
	if (sTick < 60) return;
	const long t = sTick - 60;
	if (t < 5) navi->mWhistle->mNaviOffsetVec = Vector3f(35.0f, 0.0f, 20.0f);
	if (t == 0) sFrom = navi->getPosition();
	if (t >= 5 && t < 8) st[0].button |= P2_PAD_LOCK_ON;
	if (t >= 15 && t < 23) st[0].stickY = 60;
	if (t >= 15 && t < 40) {
		const Vector3f pos = sPellet->getPosition(), cursor = navi->mWhistle->getPosition(), at = navi->getPosition();
		if (fabsf(pos.x - cursor.x) > 8.0f || fabsf(pos.z - cursor.z) > 8.0f) sHeld = false;
		sWalked = sqrtf((at.x - sFrom.x) * (at.x - sFrom.x) + (at.z - sFrom.z) * (at.z - sFrom.z));
	}
	if (t >= 45 && t < 48) st[0].button |= P2_PAD_LOCK_ON;
	static int sMost = 0;
	const int now    = sPellet->isAlive() ? sPellet->getTotalCarryPikmins() : 0;
	if (now > sMost) sMost = now;
	if (t < 200) return;
	const int group = count_formed(navi);
	const bool good = on ? sHeld && sMost == 10 && group == 10 : !sHeld && group == 20;
	result(on, good, "cursor %s the pellet while the captain walked %.0f units, %d carriers, %d left in the group", sHeld ? "stayed on" : "left", sWalked, sMost, group);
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
	} else if (strncmp(sCheck, "water:", 6) == 0) {
		check_water(st, sCheck + 6);
	} else if (strcmp(sCheck, "chain") == 0) {
		check_chain();
	} else if (strcmp(sCheck, "swarm") == 0) {
		check_swarm(st, false);
	} else if (strcmp(sCheck, "swarm:host") == 0) {
		check_swarm(st, true);
	} else if (strcmp(sCheck, "lock") == 0) {
		check_lock(st);
	} else {
		fprintf(stderr, "mppm: modern: bad MPPM_MODERN_TEST '%s'; ignored\n", sCheck);
		sCheck = nullptr;
		return 0;
	}
	return 1;
}
