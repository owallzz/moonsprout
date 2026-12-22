// Swarm to Cursor (game.swarmToCursor) and Lock-On and Charge (game.lockOn); port/include/p2_modern.h.
//
// Input: the host names the buttons (port/launcher/modern_input_host.cpp), and the pad read turns
// them into two button bits the original game never uses, before the netplay exchange. So they reach
// every peer, and replays, like any other button. Everything after that runs on every peer.
//
// Swarm: while held, the group forms up at the cursor instead of around the C-stick's direction.
// Lock-on: a press puts the cursor on the target nearest to it and keeps it there; a second press
// sends every Pikmin of the group that can do something with the target.

#include "Dolphin/pad.h"
#include "Game/CPlate.h"
#include "Game/cellPyramid.h"
#include "Game/EnemyBase.h"
#include "Game/GameSystem.h"
#include "Game/MoviePlayer.h"
#include "Game/Navi.h"
#include "Game/NaviParms.h"
#include "Game/Piki.h"
#include "Game/PikiState.h"
#include "Game/pelletMgr.h"
#include "Game/rumble.h"
#include "Iterator.h"
#include "PSSystem/PSSystemIF.h"
#include "PikiAI.h"
#include "trig.h"

#include "p2_host.h"

extern "C" int p2_game_field_play(void); // port/game/pad_menu_layout.cpp

namespace {

constexpr float kPickRange = 100.0f; // from the cursor to a target it can lock on to
constexpr float kKeepRange = 400.0f; // from the captain, before the lock lets go
constexpr int kMaxCharge   = 200;    // more than any group

struct Lock {
	Game::Creature* mTarget; // looked up again every tick before it is used
	int mType;
	unsigned mSeen; // last tick the captain was under control
};
Lock sLock[P2_MAX_NAVI];

bool formed(Game::Piki* piki, Game::Navi* navi)
{
	return piki->isAlive() && piki->mNavi == navi && piki->getCurrActionID() == PikiAI::ACT_Formation
	    && piki->getStateID() == Game::PIKISTATE_Walk;
}

bool living_enemy(Game::Creature* target)
{
	if (target->mObjectTypeID != OBJTYPE_Teki || !target->isAlive()) {
		return false;
	}
	Game::EnemyBase* enemy = static_cast<Game::EnemyBase*>(target);
	return enemy->isLivingThing() && !enemy->isUnderground();
}

// Enemies always (a flying one can still be thrown at), anything else when the group has a use for it.
bool worth_locking(Game::Navi* navi, Game::Creature* target)
{
	if (living_enemy(target)) {
		return true;
	}
	Iterator<Game::Creature> it(navi->mCPlateMgr);
	CI_LOOP(it)
	{
		Game::Piki* piki = static_cast<Game::Piki*>(*it);
		float distance;
		if (formed(piki, navi) && p2_modern_job_for(piki, target, &distance) != PikiAI::ACT_NULL) {
			return true;
		}
	}
	return false;
}

float flat_distance(const Vector3f& a, const Vector3f& b)
{
	const float dx = a.x - b.x;
	const float dz = a.z - b.z;
	return pikmin2_sqrtf(dx * dx + dz * dz);
}

Game::Creature* pick_target(Game::Navi* navi)
{
	Vector3f cursor = navi->mWhistle->getPosition();
	Sys::Sphere sphere(cursor, kPickRange);
	Game::CellIteratorArg arg(sphere);
	arg.mOptimise = true;
	Game::CellIterator it(arg);
	Game::Creature* hit = nullptr;
	float best          = kPickRange;
	CI_LOOP(it)
	{
		Game::Creature* target = static_cast<Game::Creature*>(*it);
		const Vector3f pos     = target->getPosition();
		const float distance   = flat_distance(pos, cursor);
		if (distance < best && worth_locking(navi, target)) {
			best = distance;
			hit  = target;
		}
	}
	return hit;
}

// Whether the locked target is still there: found by looking around the captain, so a pointer to
// something that has been removed is never followed.
bool still_there(Game::Navi* navi, const Lock& lock)
{
	Vector3f pos = navi->getPosition();
	Sys::Sphere sphere(pos, kKeepRange);
	Game::CellIteratorArg arg(sphere);
	arg.mOptimise = true;
	Game::CellIterator it(arg);
	CI_LOOP(it)
	{
		Game::Creature* target = static_cast<Game::Creature*>(*it);
		if (target != lock.mTarget) {
			continue;
		}
		if (target->mObjectTypeID != lock.mType || !target->isAlive()) {
			return false;
		}
		return target->mObjectTypeID != OBJTYPE_Teki || living_enemy(target);
	}
	return false;
}

void feedback(Game::Navi* navi, u32 sound)
{
	PSSystem::spSysIF->playSystemSe(sound, 0);
	Game::rumbleMgr->startRumble(Game::RUMBLETYPE_Nudge, navi->mNaviIndex);
}

// Sends the group. Returns how many went.
int charge(Game::Navi* navi, Game::Creature* target)
{
	// First the list, then the jobs: starting one takes the Pikmin out of the group being walked.
	static Game::Piki* sGroup[kMaxCharge];
	int count = 0;
	Iterator<Game::Creature> it(navi->mCPlateMgr);
	CI_LOOP(it)
	{
		Game::Piki* piki = static_cast<Game::Piki*>(*it);
		if (count < kMaxCharge && formed(piki, navi)) {
			sGroup[count++] = piki;
		}
	}
	int room = kMaxCharge * 10;
	if (target->mObjectTypeID == OBJTYPE_Pellet) {
		Game::Pellet* pellet = static_cast<Game::Pellet*>(target);
		room                 = pellet->getPelletConfigMax() - pellet->getTotalCarryPikmins();
	}
	int sent = 0;
	for (int i = 0; i < count && room > 0; i++) {
		Game::Piki* piki = sGroup[i];
		float distance   = 0.0f;
		const int job    = p2_modern_job_for(piki, target, &distance);
		if (job == PikiAI::ACT_NULL) {
			continue;
		}
		if (gP2Config.bluesOnlyInWater && !p2_modern_can_swim(piki) && !p2_modern_path_clear(piki, target, distance)) {
			continue;
		}
		if (p2_modern_start_job(piki, job, target)) {
			sent++;
			room -= piki->getKind() == Game::Purple ? 10 : 1;
		}
	}
	return sent;
}

} // namespace

extern "C" void p2_game_modern_pad(PADStatus* status)
{
	if (!gP2Config.swarmToCursor && !gP2Config.lockOn) {
		return;
	}
	const bool play = p2_game_field_play() != 0;
	for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
		PADStatus& pad = status[port];
		if (pad.err != PAD_ERR_NONE) {
			continue;
		}
		unsigned short taken = 0;
		const int held       = p2_host_modern_buttons(port, gP2Config.swarmToCursor, gP2Config.lockOn, &taken);
		if (!play) {
			continue; // menus and cutscenes keep the button's usual meaning
		}
		pad.button &= ~taken;
		if (held & 1) {
			pad.button |= P2_PAD_SWARM;
		}
		if (held & 2) {
			pad.button |= P2_PAD_LOCK_ON;
		}
	}
}

bool p2_modern_swarm(Game::Navi* navi, float* dirX, float* dirZ)
{
	if (!gP2Config.swarmToCursor || navi->mController1 == nullptr || !(navi->mController1->getButton() & P2_PAD_SWARM)
	    || Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive) {
		return false;
	}
	const float x      = navi->mWhistle->mNaviOffsetVec.x;
	const float z      = navi->mWhistle->mNaviOffsetVec.z;
	const float length = pikmin2_sqrtf(x * x + z * z);
	if (length < 1.0f) {
		*dirX = pikmin2_sinf(navi->mFaceDir);
		*dirZ = pikmin2_cosf(navi->mFaceDir);
	} else {
		*dirX = x / length;
		*dirZ = z / length;
	}
	return true;
}

void p2_modern_lock_reset(Game::Navi* navi)
{
	if (navi->mNaviIndex < P2_MAX_NAVI) {
		sLock[navi->mNaviIndex].mTarget = nullptr;
	}
}

bool p2_modern_locked(Game::Navi* navi)
{
	return navi->mNaviIndex < P2_MAX_NAVI && sLock[navi->mNaviIndex].mTarget != nullptr;
}

bool p2_modern_lock_offset(Game::Navi* navi, float* offsetX, float* offsetZ)
{
	if (navi->mNaviIndex >= P2_MAX_NAVI) {
		return false;
	}
	Lock& lock          = sLock[navi->mNaviIndex];
	const unsigned now  = Game::gameSystem->mFrameTimer;
	const bool in_touch = now - lock.mSeen <= 3; // else this captain was left, or fell over
	lock.mSeen          = now;
	Controller* pad     = navi->mController1;
	if (!gP2Config.lockOn || pad == nullptr || Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive) {
		lock.mTarget = nullptr;
		return false;
	}
	if (lock.mTarget != nullptr
	    && (!in_touch || (pad->getButtonDown() & Controller::PRESS_B) || !still_there(navi, lock))) {
		lock.mTarget = nullptr;
	}
	if (pad->getButtonDown() & P2_PAD_LOCK_ON) {
		if (lock.mTarget == nullptr) {
			Game::Creature* target = pick_target(navi);
			if (target != nullptr) {
				lock.mTarget = target;
				lock.mType   = target->mObjectTypeID;
				feedback(navi, PSSE_SY_MENU_CURSOR);
			} else {
				PSSystem::spSysIF->playSystemSe(PSSE_SY_MENU_ERROR, 0);
			}
		} else {
			// Sent, or nobody here can do anything with it: either way the cursor is free again.
			const int sent = charge(navi, lock.mTarget);
			feedback(navi, sent > 0 ? PSSE_SY_MENU_DECIDE : PSSE_SY_MENU_CANCEL);
			lock.mTarget = nullptr;
		}
	}
	if (lock.mTarget == nullptr) {
		return false;
	}
	const Vector3f to   = lock.mTarget->getPosition();
	const Vector3f from = navi->getPosition();
	const float reach   = navi->getParms()->mNaviParms.mMaxCursorMoveRadius();
	const float length  = flat_distance(to, from);
	const float scale   = length > reach ? reach / length : 1.0f;
	*offsetX            = (to.x - from.x) * scale;
	*offsetZ            = (to.z - from.z) * scale;
	return true;
}
