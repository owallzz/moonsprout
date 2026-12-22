// Fast Pluck (game.fastPluck; port/include/p2_modern.h). The game already has a shorter pull for the
// second sprout of a row (NUKU3 / NUKARE3); the setting uses it from the first one (naviState.cpp),
// plays it at double speed, and keeps going while A is held.

#include "Game/Navi.h"
#include "Game/Piki.h"
#include "Controller.h"

#include "p2_host.h"

float p2_modern_motion_speed(Game::FakePiki* who, int anim)
{
	if (!gP2Config.fastPluck) {
		return 30.0f;
	}
	const bool pull = who->isNavi() ? (anim == Game::IPikiAnims::NUKU || anim == Game::IPikiAnims::NUKU3)
	                                : (anim == Game::IPikiAnims::NUKARERU || anim == Game::IPikiAnims::NUKARE3);
	return pull ? 60.0f : 30.0f;
}

bool p2_modern_keep_plucking(Game::Navi* navi)
{
	return gP2Config.fastPluck && navi->mController1 != nullptr && navi->mController1->isButtonHeld(JUTGamePad::PRESS_A);
}
