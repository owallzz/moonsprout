// Jobs the Pikmin can do, for the Modern Controls that hand them out (Task Chaining, Lock-On and
// Charge; port/include/p2_modern.h). The same rules as Piki::graspSituation_Fast and
// Piki::checkInvokeAI, without the short search ranges, and only for the lasting jobs: carrying,
// attacking, digging, building and gathering (not 2-Player Battle fights or rescues).

#include "Game/cellPyramid.h"
#include "Game/EnemyBase.h"
#include "Game/Entities/ItemBarrel.h"
#include "Game/Entities/ItemBigFountain.h"
#include "Game/Entities/ItemBridge.h"
#include "Game/Entities/ItemGate.h"
#include "Game/Entities/ItemPlant.h"
#include "Game/Entities/ItemRock.h"
#include "Game/Entities/ItemTreasure.h"
#include "Game/Entities/ItemWeed.h"
#include "Game/GameSystem.h"
#include "Game/Navi.h"
#include "Game/Piki.h"
#include "Game/gamePlayData.h"
#include "Game/pelletMgr.h"
#include "PikiAI.h"
#include "trig.h"

#include "p2_host.h"

namespace {

// A gate next to a poison pipe is left alone until White Pikmin are known (graspSituation_Fast).
bool gate_is_poisoned(Game::ItemGate* gate, Game::Piki* piki)
{
	if (!Game::gameSystem->isStoryMode() || Game::playData->hasMetPikmin(Game::White) || piki->getKind() == Game::White) {
		return false;
	}
	Vector3f pos = gate->getPosition();
	Sys::Sphere sphere(pos, 200.0f);
	Game::CellIteratorArg arg(sphere);
	Game::CellIterator it(arg);
	CI_LOOP(it)
	{
		Game::Creature* c = static_cast<Game::Creature*>(*it);
		if (c->isTeki() && c->isAlive() && static_cast<Game::EnemyBase*>(c)->getEnemyTypeID() == Game::EnemyTypeID::EnemyID_GasHiba) {
			return true;
		}
	}
	return false;
}

} // namespace

int p2_modern_job_for(Game::Piki* piki, Game::Creature* target, float* distance)
{
	const bool swims = p2_modern_can_swim(piki);
	if (!target->isAlive() || piki->isZikatu()) {
		return PikiAI::ACT_NULL;
	}
	switch (target->mObjectTypeID) {
	case OBJTYPE_Pellet: {
		Game::Pellet* pellet = static_cast<Game::Pellet*>(target);
		if (pellet->mCaptureMatrix || pellet->getFreeStickSlot() == -1 || pellet->discoverDisabled() || (!swims && pellet->inWater())) {
			return PikiAI::ACT_NULL;
		}
		if (Game::gameSystem->isVersusMode() && pellet->getBedamaColor() == piki->getKind()) {
			return PikiAI::ACT_NULL;
		}
		if (pellet->getKind() == PelletType::Upgrade && Game::gameSystem->isStoryMode()
		    && !Game::playData->isFindItemDemoFlag(pellet->getConfigIndex())) {
			return PikiAI::ACT_NULL;
		}
		*distance = pellet->calcSphereDistance(piki);
		return PikiAI::ACT_Transport;
	}
	case OBJTYPE_Gate: {
		Game::ItemGate* gate = static_cast<Game::ItemGate*>(target);
		if (piki->gasInvicible() || gate_is_poisoned(gate, piki)) {
			return PikiAI::ACT_NULL;
		}
		*distance = gate->getWorkDistance(piki->mBoundingSphere);
		return PikiAI::ACT_BreakGate;
	}
	case OBJTYPE_Bridge: {
		Game::ItemBridge::Item* bridge = static_cast<Game::ItemBridge::Item*>(target);
		Vector3f pos                   = piki->getPosition();
		if (piki->gasInvicible() || !bridge->workable(pos)) {
			return PikiAI::ACT_NULL;
		}
		*distance = bridge->getWorkDistance(piki->mBoundingSphere);
		return PikiAI::ACT_Bridge;
	}
	case OBJTYPE_Rock:
		*distance = static_cast<Game::ItemRock::Item*>(target)->getWorkDistance(piki->mBoundingSphere);
		return PikiAI::ACT_BreakRock;
	case OBJTYPE_BigFountain:
		*distance = static_cast<Game::ItemBigFountain::Item*>(target)->getWorkDistance(piki->mBoundingSphere);
		return PikiAI::ACT_BreakRock;
	case OBJTYPE_Barrel:
		if (!swims && target->inWater()) {
			return PikiAI::ACT_NULL;
		}
		*distance = static_cast<Game::ItemBarrel::Item*>(target)->getWorkDistance(piki->mBoundingSphere);
		return PikiAI::ACT_BreakRock;
	case OBJTYPE_Treasure: {
		Game::ItemTreasure::Item* treasure = static_cast<Game::ItemTreasure::Item*>(target);
		if (!treasure->isVisible() && piki->getKind() != Game::White) {
			return PikiAI::ACT_NULL;
		}
		*distance = treasure->getWorkDistance(piki->mBoundingSphere);
		return PikiAI::ACT_BreakRock;
	}
	case OBJTYPE_Ujamushi:
	case OBJTYPE_Weed: {
		if (target->getFlockMgr() == nullptr || !target->getFlockMgr()->isAttackable()) {
			return PikiAI::ACT_NULL;
		}
		Sys::Sphere& flock = target->getFlockMgr()->mActivationSpherePosition;
		Vector3f pos       = piki->getPosition();
		const float gap    = flock.mPosition.distance(pos) - flock.mRadius;
		*distance          = gap > 0.0f ? gap : 0.0f;
		return PikiAI::ACT_Weed;
	}
	case OBJTYPE_Plant: {
		Game::ItemPlant::Plant* plant = static_cast<Game::ItemPlant::Plant*>(target);
		if (!plant->hasFruits()) {
			return PikiAI::ACT_NULL; // nothing to gather: the job would end as soon as it began
		}
		Vector3f plantPos = plant->getPosition();
		*distance         = plantPos.distance(piki->mBoundingSphere.mPosition);
		return PikiAI::ACT_Crop;
	}
	case OBJTYPE_Teki: {
		Game::EnemyBase* enemy = static_cast<Game::EnemyBase*>(target);
		if (enemy->isFlying() || !enemy->isLivingThing() || enemy->isUnderground() || (!swims && enemy->inWater())) {
			return PikiAI::ACT_NULL;
		}
		*distance = enemy->calcSphereDistance(piki);
		return PikiAI::ACT_Attack;
	}
	default:
		return PikiAI::ACT_NULL;
	}
}

bool p2_modern_start_job(Game::Piki* piki, int job, Game::Creature* target)
{
	switch (job) {
	case PikiAI::ACT_Transport: {
		PikiAI::ActTransportArg arg;
		piki->setActTransportArg(arg);
		arg.mPellet = static_cast<Game::Pellet*>(target);
		return piki->mBrain->start(job, &arg);
	}
	case PikiAI::ACT_Attack: {
		PikiAI::ActAttackArg arg;
		arg.mCreature = target;
		arg.mCollPart = nullptr;
		return piki->mBrain->start(job, &arg);
	}
	case PikiAI::ACT_BreakGate: {
		PikiAI::ActBreakGateArg arg;
		arg.mGate = static_cast<Game::ItemGate*>(target);
		return piki->mBrain->start(job, &arg);
	}
	case PikiAI::ACT_Bridge: {
		PikiAI::ActBridgeArg arg;
		arg.mBridge = static_cast<Game::ItemBridge::Item*>(target);
		return piki->mBrain->start(job, &arg);
	}
	case PikiAI::ACT_BreakRock: {
		PikiAI::ActBreakRockArg arg;
		arg.mRock = static_cast<Game::ItemRock::Item*>(target); // rocks, geysers, clogs and buried treasure alike, as checkInvokeAI
		return piki->mBrain->start(job, &arg);
	}
	case PikiAI::ACT_Crop: {
		PikiAI::ActCropArg arg;
		arg.mCreature = target;
		return piki->mBrain->start(job, &arg);
	}
	case PikiAI::ACT_Weed: {
		PikiAI::ActWeedArg arg;
		arg.mWeed = static_cast<Game::ItemWeed::Item*>(target);
		return piki->mBrain->start(job, &arg);
	}
	default:
		return false;
	}
}

// Whether a Pikmin can walk straight at the target: no step it cannot climb or would fall from, and
// no water on the way for one that drowns. Walls without a step (a closed gate) are not seen here.
bool p2_modern_path_clear(Game::Piki* piki, Game::Creature* target, float distance)
{
	const Vector3f from = piki->getPosition();
	const Vector3f to   = target->getPosition();
	const float dx      = to.x - from.x;
	const float dz      = to.z - from.z;
	const float length  = pikmin2_sqrtf(dx * dx + dz * dz);
	if (length < 1.0f) {
		return true;
	}
	const bool swims = p2_modern_can_swim(piki);
	const float end  = distance < length ? distance : length;
	float y          = from.y;
	for (float along = 20.0f; along < end; along += 20.0f) {
		const float x     = from.x + dx / length * along;
		const float z     = from.z + dz / length * along;
		const float floor = p2_modern_floor(x, y, z);
		if (absF(floor - y) > 25.0f || (!swims && p2_modern_floor_in_water(x, y, z))) {
			return false;
		}
		y = floor;
	}
	return true;
}
