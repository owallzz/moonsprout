// Task Chaining (game.taskChaining; port/include/p2_modern.h): Pikmin that finish a job look for the
// next one of the same kind farther away than they do on their own (30 to 100 units, by kind).
//
// Brain::exec notes the job that ended; Piki::checkInvokeAI asks here when its own search finds
// nothing, for the next ten seconds. Calling the Pikmin back to the group ends it.

#include "Game/cellPyramid.h"
#include "Game/GameSystem.h"
#include "Game/MoviePlayer.h"
#include "Game/Piki.h"
#include "Game/PikiMgr.h"
#include "Game/pelletMgr.h"
#include "Iterator.h"
#include "PikiAI.h"

#include "p2_host.h"

namespace {

constexpr unsigned kLookFrames = 300;    // ten seconds
constexpr float kRange         = 250.0f; // to the next job
constexpr float kAttackRange   = 150.0f; // shorter, so they do not run off to wake something bigger
constexpr int kStuckTicks      = 45;

unsigned frame() { return Game::gameSystem->mFrameTimer; }

// Pikmin around this one that are looking for things to carry too.
int carriers_nearby(Game::Piki* piki)
{
	int count    = 0;
	Vector3f pos = piki->getPosition();
	Iterator<Game::Piki> it(Game::pikiMgr);
	CI_LOOP(it)
	{
		Game::Piki* other = *it;
		if (!other->isAlive() || other->mP2Chain.mJob != PikiAI::ACT_Transport || other->mP2Chain.mUntil <= frame()
		    || other->isStickTo()) {
			continue;
		}
		Vector3f otherPos = other->getPosition();
		if (otherPos.distance(pos) < kRange) {
			count += other->getKind() == Game::Purple ? 10 : 1;
		}
	}
	return count;
}

} // namespace

void p2_modern_job_ended(Game::Piki* piki, int job, bool success)
{
	if (!gP2Config.taskChaining) {
		return;
	}
	switch (job) {
	case PikiAI::ACT_Crop:
		break; // ends as a failure when the last berry is gone
	case PikiAI::ACT_Transport:
	case PikiAI::ACT_Attack:
	case PikiAI::ACT_BreakGate:
	case PikiAI::ACT_BreakRock:
	case PikiAI::ACT_Weed:
	case PikiAI::ACT_Bridge:
		if (!success) {
			return;
		}
		break;
	default:
		return;
	}
	piki->mP2Chain.mJob     = (unsigned char)job;
	piki->mP2Chain.mUntil   = frame() + kLookFrames;
	piki->mP2Chain.mWalking = 0;
}

int p2_modern_next_job(Game::Piki* piki, int action, Game::Creature** target)
{
	P2ChainState& chain = piki->mP2Chain;
	if (!gP2Config.taskChaining || chain.mUntil <= frame() || piki->getCurrActionID() == PikiAI::ACT_Formation) {
		return action;
	}
	if (Game::moviePlayer != nullptr && Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive) {
		return action;
	}
	const float range   = chain.mJob == PikiAI::ACT_Attack ? kAttackRange : kRange;
	float best          = range;
	Game::Creature* hit = nullptr;
	int carriers        = -1;

	Vector3f pos = piki->getPosition();
	Sys::Sphere sphere(pos, range);
	Game::CellIteratorArg arg(sphere);
	arg.mOptimise = true;
	Game::CellIterator it(arg);
	CI_LOOP(it)
	{
		Game::Creature* creature = static_cast<Game::Creature*>(*it);
		float distance           = 0.0f;
		if (p2_modern_job_for(piki, creature, &distance) != chain.mJob || !(distance < best)) {
			continue;
		}
		if (chain.mJob == PikiAI::ACT_Transport) {
			// Not to something too heavy for the ones here to lift.
			Game::Pellet* pellet = static_cast<Game::Pellet*>(creature);
			if (carriers < 0) {
				carriers = carriers_nearby(piki);
			}
			if (pellet->getTotalCarryPikmins() + carriers < pellet->getPelletConfigMin()) {
				continue;
			}
		}
		if (!p2_modern_path_clear(piki, creature, distance)) {
			continue;
		}
		best = distance;
		hit  = creature;
	}
	if (hit == nullptr) {
		return action;
	}
	*target         = hit;
	chain.mWalking  = 1;
	chain.mTicks    = 0;
	chain.mDistance = best;
	chain.mStartX = chain.mLastX = pos.x;
	chain.mStartZ = chain.mLastZ = pos.z;
	return chain.mJob;
}

bool p2_modern_chain_stuck(Game::Piki* piki)
{
	P2ChainState& chain = piki->mP2Chain;
	if (!chain.mWalking) {
		return false;
	}
	Vector3f pos = piki->getPosition();
	const float dx     = pos.x - chain.mStartX;
	const float dz     = pos.z - chain.mStartZ;
	const float to_go  = chain.mDistance - 30.0f;
	if (!gP2Config.taskChaining || piki->getCurrActionID() != chain.mJob || piki->isStickTo() || to_go <= 0.0f
	    || dx * dx + dz * dz >= to_go * to_go) {
		chain.mWalking = 0; // there, or doing something else
		return false;
	}
	if (++chain.mTicks < kStuckTicks) {
		return false;
	}
	const float mx = pos.x - chain.mLastX;
	const float mz = pos.z - chain.mLastZ;
	chain.mTicks   = 0;
	chain.mLastX   = pos.x;
	chain.mLastZ   = pos.z;
	if (mx * mx + mz * mz >= 100.0f) {
		return false;
	}
	chain.mWalking = 0; // held up by something on the way: stay here instead
	chain.mUntil   = 0;
	return true;
}
