// Blues Only in Water (game.bluesOnlyInWater; port/include/p2_modern.h).
//
// Throwing: a Pikmin that would drown is not thrown when it would come down in water. It stays in the
// captain's hand while the captain stands in water (put down there it would drown too), and is put
// back in the group otherwise. Following: a Pikmin in the group stops at the water's edge, or slides
// along it when that still brings it closer, instead of wading in after its captain.
//
// Not covered: a Pikmin knocked, blown or carried into water still drowns, as in the original game.

#include "Game/AIConstants.h"
#include "Game/CurrTriInfo.h"
#include "Game/MapMgr.h"
#include "Game/MoviePlayer.h"
#include "Game/Navi.h"
#include "Game/NaviParms.h"
#include "Game/Piki.h"
#include "Game/PikiState.h"
#include "Game/PlatInstance.h"
#include "Game/WaterBox.h"
#include "Game/seaMgr.h"
#include "PikiAI.h"
#include "PSSystem/PSSystemIF.h"
#include "trig.h"

#include "p2_host.h"

namespace {

// A Pikmin's own size (Piki::changeShape), as the game's water test uses it.
constexpr float kPikiRadius = 4.0f;
// Where the water is looked for ahead of a walking Pikmin (it covers up to 6 units a tick).
constexpr float kAhead[] = { 7.0f, 14.0f, 21.0f };
// Many shores only slope into the water, so its edge is a height: how far above it a Pikmin stops,
// and how far above it one that was pushed there by the others walks out again.
constexpr float kStopAbove  = 4.0f;
constexpr float kLeaveAbove = 2.5f;

} // namespace

// The floor under (x, z) near height y: the map, or a platform (a bridge) above it.
float p2_modern_floor(float x, float y, float z)
{
	Game::CurrTriInfo info;
	info.mPosition        = Vector3f(x, y, z);
	info.mUpdateOnNewMaxY = false;
	Game::mapMgr->getCurrTri(info);
	float floor = info.mMinY;
	if (Game::platMgr != nullptr) {
		info.mMinY = FLOAT_DIST_MIN;
		Game::platMgr->getCurrTri(info);
		if (info.mMinY > floor) {
			floor = info.mMinY;
		}
	}
	return floor;
}

bool p2_modern_can_swim(Game::Piki* piki)
{
	return piki->getKind() == Game::Blue || piki->getKind() == Game::Bulbmin;
}

// True when a Pikmin standing on the floor at (x, z) would be in water, or less than `above` over it.
bool p2_modern_floor_in_water(float x, float y, float z, float above)
{
	if (Game::mapMgr == nullptr || Game::mapMgr->mSeaMgr == nullptr) {
		return false;
	}
	Vector3f at(x, y, z);
	Sys::Sphere sphere(at, kPikiRadius);
	if (Game::mapMgr->mSeaMgr->findWater2d(sphere) == nullptr) {
		return false; // no water anywhere above or below: the usual case, and a cheap one
	}
	sphere.mPosition.y = p2_modern_floor(x, y, z) - above;
	return Game::mapMgr->findWater(sphere) != nullptr;
}

bool p2_modern_throw_into_water(Game::Navi* navi, Game::Piki* piki)
{
	if (!gP2Config.bluesOnlyInWater || piki == nullptr || p2_modern_can_swim(piki) || Game::mapMgr == nullptr
	    || Game::mapMgr->mSeaMgr == nullptr) {
		return false;
	}
	// The flight Navi::throwPiki gives it: from behind the captain, over the cursor point.
	const Vector3f cursor  = navi->mWhistle->getPosition();
	const Vector3f naviPos = navi->getPosition();
	const float startX     = naviPos.x - 15.0f * pikmin2_sinf(navi->mFaceDir);
	const float startZ     = naviPos.z - 15.0f * pikmin2_cosf(navi->mFaceDir);
	const float startY     = naviPos.y + 10.0f;
	const float gravity    = Game::_aiConstants->mGravity.mData;
	const bool purple      = piki->getKind() == Game::Purple;

	float peakTime = 0.5f * navi->getParms()->mNaviParms.mLandingTime.mValue;
	if (purple) {
		peakTime *= 0.5f;
	}
	if (!(peakTime > 0.0f) || !(gravity > 0.0f)) {
		return false;
	}
	const float speedY = peakTime * (0.5f * gravity) + piki->getThrowHeight() / peakTime;
	float flightTime   = speedY / gravity;
	if (purple) {
		flightTime *= 0.5f;
	}
	flightTime *= 2.0f;
	float velX = (cursor.x - startX) / flightTime;
	float velZ = (cursor.z - startZ) / flightTime;
	if (!(navi->mSceneAnimationTimer > 0.0f)) {
		velX += navi->mVelocity.x; // a walking captain's speed carries over
		velZ += navi->mVelocity.z;
	}

	if (purple) {
		// Stops at the top of its flight and pounds straight down.
		const float topTime = speedY / gravity;
		return p2_modern_floor_in_water(startX + velX * topTime, startY, startZ + velZ * topTime);
	}
	// Down from the top of the flight until it meets the floor. Flowers glide, but over the same spot.
	const float step = 1.0f / 30.0f;
	for (float t = speedY / gravity; t < 4.0f; t += step) {
		const float x = startX + velX * t;
		const float z = startZ + velZ * t;
		const float y = startY + speedY * t - 0.5f * gravity * t * t;
		Vector3f at(x, y, z);
	Sys::Sphere sphere(at, kPikiRadius);
		if (Game::mapMgr->findWater(sphere) != nullptr) {
			return true;
		}
		if (y <= p2_modern_floor(x, naviPos.y, z)) {
			return false;
		}
	}
	return false;
}

int p2_modern_throw_release(Game::Navi* navi, Game::Piki* piki, unsigned char* held)
{
	if (!gP2Config.bluesOnlyInWater || p2_modern_can_swim(piki)) {
		return P2_THROW_GO;
	}
	const bool wading   = navi->inWater();
	const bool released = (navi->mController1->getButtonUp() & Controller::PRESS_A) != 0;
	if (*held && !released) {
		// Kept in hand since an earlier release: out of the water it goes back to the group.
		if (wading) {
			return P2_THROW_HOLD;
		}
		return P2_THROW_PUT_BACK;
	}
	if (!p2_modern_throw_into_water(navi, piki)) {
		return P2_THROW_GO;
	}
	PSSystem::spSysIF->playSystemSe(PSSE_SY_MENU_ERROR, 0);
	if (wading) {
		*held = 1;
		return P2_THROW_HOLD;
	}
	return P2_THROW_PUT_BACK;
}

bool p2_modern_keep_in_hand(Game::Navi* navi, Game::Piki* piki)
{
	return gP2Config.bluesOnlyInWater && navi->inWater() && !p2_modern_can_swim(piki);
}

namespace {

bool way_is_dry(const Vector3f& pos, float dirX, float dirZ)
{
	for (float ahead : kAhead) {
		if (p2_modern_floor_in_water(pos.x + dirX * ahead, pos.y, pos.z + dirZ * ahead, kStopAbove)) {
			return false;
		}
	}
	return true;
}

void move(Game::Piki* piki, float velX, float velZ)
{
	piki->mTargetVelocity.x = velX;
	piki->mTargetVelocity.z = velZ;
	piki->mVelocity.x       = velX;
	piki->mVelocity.z       = velZ;
}

// At the very edge: walks straight up the shore. False when it is not, or has nowhere to go.
bool leave_edge(Game::Piki* piki)
{
	const Vector3f pos = piki->getPosition();
	if (!p2_modern_floor_in_water(pos.x, pos.y, pos.z, kLeaveAbove)) {
		return false;
	}
	float best = pos.y;
	float outX = 0.0f, outZ = 0.0f;
	for (int i = 0; i < 8; i++) {
		const float angle = 0.7853982f * (float)i;
		const float x     = pikmin2_sinf(angle);
		const float z     = pikmin2_cosf(angle);
		const float floor = p2_modern_floor(pos.x + x * 14.0f, pos.y, pos.z + z * 14.0f);
		if (floor > best && floor < pos.y + 20.0f
		    && !p2_modern_floor_in_water(pos.x + x * 14.0f, pos.y, pos.z + z * 14.0f, kLeaveAbove)) {
			best = floor;
			outX = x;
			outZ = z;
		}
	}
	if (outX == 0.0f && outZ == 0.0f) {
		return false;
	}
	move(piki, outX * 120.0f, outZ * 120.0f);
	return true;
}

} // namespace

void p2_modern_keep_dry(Game::Piki* piki)
{
	if (!gP2Config.bluesOnlyInWater || p2_modern_can_swim(piki) || piki->mWaterBox != nullptr
	    || piki->getCurrActionID() != PikiAI::ACT_Formation || piki->getStateID() != Game::PIKISTATE_Walk) {
		return;
	}
	if (Game::moviePlayer != nullptr && Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive) {
		return; // cutscenes place and walk the Pikmin themselves
	}
	if (leave_edge(piki)) {
		return;
	}
	const float velX  = piki->mTargetVelocity.x;
	const float velZ  = piki->mTargetVelocity.z;
	const float speed = pikmin2_sqrtf(velX * velX + velZ * velZ);
	if (speed < 1.0f) {
		return;
	}
	const Vector3f pos = piki->getPosition();
	const float dirX   = velX / speed;
	const float dirZ   = velZ / speed;
	if (way_is_dry(pos, dirX, dirZ)) {
		return;
	}
	// Along the edge, on the side that still brings it closest, or not at all.
	for (int i = 1; i <= 5; i++) {
		const float turn = 0.2617994f * (float)i; // 15 degrees
		const float s    = pikmin2_sinf(turn);
		const float c    = pikmin2_cosf(turn);
		for (int side = 0; side < 2; side++) {
			const float t = side == 0 ? s : -s;
			const float x = dirX * c + dirZ * t;
			const float z = dirZ * c - dirX * t;
			if (way_is_dry(pos, x, z)) {
				move(piki, x * speed * c, z * speed * c);
				return;
			}
		}
	}
	move(piki, 0.0f, 0.0f);
}
