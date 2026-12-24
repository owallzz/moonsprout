// Co-op story: when the screen splits, who controls whom, and which captain a cutscene is about.
// See port/include/p2_coop.h and docs/COOP_STORY.md. Host-only file.
#include "Game/BaseGameSection.h"
#include "Game/CameraMgr.h"
#include "Game/GameSystem.h"
#include "Game/MoviePlayer.h"
#include "Game/Navi.h"
#include "Game/Piki.h"
#include "Game/SingleGame.h"
#include "Game/SingleGameSection.h"
#include "Game/gamePlayData.h"
#include "Controller.h"
#include "og/Screen/DopingScreen.h"
#include "og/Screen/NaviLifeGauge.h"
#include "og/Screen/PikminCounter.h"
#include "og/Screen/ogScreen.h"
#include "og/newScreen/ogUtil.h"
#include "Dolphin/pad.h"
#include "JSystem/JUtility/JUTGamePad.h"
#include "p2_host.h"

#include <stdio.h>
#include <string.h>

extern "C" int gP2CoopSplit = 0;

namespace {

// Player 2 leaves after this many ticks without a controller (2 seconds), so a wireless controller
// that drops out for a moment does not end the split.
const int kPadGoneTicks = 60;
// How close the other captain has to stand to a cave entrance for their squad to come along.
const f32 kCaveCompanyRange = 250.0f;

const f32 kHalfScreen = 240.0f; // in HUD units
const f32 kSprayShift = 85.0f;

bool sActive   = false;
int sPadGone   = kPadGoneTicks;
int sFocus     = NAVIID_Olimar; // the captain the running cutscene is about
bool sBound    = false; // sActive when the controllers were last handed out
int sStartPort = 0;             // pad port whose START was read last
int sMenuPort  = 0;             // pad port that opened the current menu

bool story() { return Game::gameSystem != nullptr && Game::gameSystem->isStoryMode(); }

bool both_alive()
{
	if (Game::naviMgr == nullptr) return false;
	Game::Navi* olimar = Game::naviMgr->getAt(NAVIID_Olimar);
	Game::Navi* louie  = Game::naviMgr->getAt(NAVIID_Louie);
	return olimar != nullptr && louie != nullptr && olimar->isAlive() && louie->isAlive();
}

void update_active()
{
	if (JUTGamePad::mPadStatus[1].err == PAD_ERR_NONE) {
		sPadGone = 0;
	} else if (sPadGone < kPadGoneTicks) {
		sPadGone++;
	}
	sActive = (gP2Config.coopStory != 0 || p2_net_story()) && sPadGone < kPadGoneTicks;
}

bool playing(Game::SingleGameSection* section)
{
	if (section->mCurrentState == nullptr) return false;
	const int state = section->mCurrentState->mId;
	return state == Game::SingleGame::SGS_Game || state == Game::SingleGame::SGS_Cave;
}

// The split may change now: no cutscene, menu, pause or camera move that belongs to the current layout.
bool can_change(Game::SingleGameSection* section)
{
	return !Game::moviePlayer->isFlag(Game::MVP_IsActive) && Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive)
	    && !Game::gameSystem->paused() && !Game::gameSystem->mIsFrozen && !section->mOpenMenuFlags && !section->mIsExitingMap
	    && !Game::cameraMgr->isChangePlayer();
}

} // namespace

int p2_coop_active(void) { return sActive && story() ? 1 : 0; }

void p2_coop_on_player_mode(int playerMode)
{
	const int split = playerMode == NAVIID_Multiplayer && story() ? 1 : 0;
	if (split != gP2CoopSplit) {
		printf("mppm: coop: %s\n", split ? "split screen" : "full screen");
		fflush(stdout);
	}
	gP2CoopSplit = split;
}

void p2_coop_tick(Game::SingleGameSection* section)
{
	update_active();
	if (!playing(section)) {
		// The day's end keeps the split until its cutscene takes the screen; every other state is a
		// menu or a load, which starts the next area in one-captain mode.
		if (section->mCurrentState == nullptr || section->mCurrentState->mId != Game::SingleGame::SGS_DayEnd) {
			if (gP2CoopSplit) {
				section->mSplit                = 0.0f;
				section->mSecondViewportHeight = 1.0f;
				if (section->mSplitter != nullptr) section->mSplitter->split2(1.0f);
			}
			gP2CoopSplit = 0;
		}
		return;
	}
	if (Game::naviMgr == nullptr || Game::cameraMgr == nullptr || Game::moviePlayer == nullptr) return;

	const bool want = sActive && both_alive();
	if (want && !gP2CoopSplit && can_change(section)) {
		// Both captains are playable from the start, so the lesson on switching captains and Louie's
		// introduction, which are about the Y button, are not shown.
		Game::playData->setDemoFlag(Game::DEMO_Unlock_Captain_Switch);
		Game::playData->setDemoFlag(Game::DEMO_First_Use_Louie);
		if (section->getTimerType() == Game::DEMOTIMER_Unlock_Switch_To_Louie) {
			section->disableTimer(Game::DEMOTIMER_Unlock_Switch_To_Louie);
		}
		section->setPlayerMode(NAVIID_Multiplayer);
		section->setCamController();
	} else if (!want && gP2CoopSplit && can_change(section)) {
		section->setPlayerMode(Game::naviMgr->getAt(NAVIID_Olimar)->isAlive() ? NAVIID_Olimar : NAVIID_Louie);
		section->setCamController();
	} else if (sBound != sActive && !gP2CoopSplit && can_change(section)) {
		section->setCamController(); // one captain down: hand the other to the player who is here
	}
}

void p2_coop_bind(Game::BaseGameSection* section, int playerMode)
{
	sBound = sActive;
	// Louie stays with player 2 when Olimar is down. (While both stand, this mode is only a cutscene.)
	if (!p2_coop_active() || playerMode != NAVIID_Louie || section->mControllerP2 == nullptr) return;
	Game::Navi* olimar = Game::naviMgr->getAt(NAVIID_Olimar);
	Game::Navi* louie  = Game::naviMgr->getAt(NAVIID_Louie);
	if (olimar->isAlive()) return;
	louie->mController1 = section->mControllerP2;
	louie->mController2 = section->mControllerP2;
}

void p2_coop_movie_play(Vector3f& origin, const char* name, int naviID)
{
	if (!gP2CoopSplit || !story()) return;
	Game::Navi* olimar = Game::naviMgr->getAt(NAVIID_Olimar);
	Game::Navi* louie  = Game::naviMgr->getAt(NAVIID_Louie);
	if (name != nullptr && strcmp(name, "s03_orimadown") == 0) {
		sFocus = naviID == NAVIID_Louie ? NAVIID_Louie : NAVIID_Olimar;
	} else {
		Vector3f olimarPos = olimar->getPosition();
		Vector3f louiePos  = louie->getPosition();
		sFocus             = origin.sqrDistance(louiePos) < origin.sqrDistance(olimarPos) ? NAVIID_Louie : NAVIID_Olimar;
	}
	Game::BaseGameSection* section   = Game::gameSystem->getSection();
	Game::moviePlayer->mTargetNavi   = sFocus == NAVIID_Louie ? louie : olimar;
	Game::moviePlayer->mActingCamera = sFocus == NAVIID_Louie ? section->mLouieCamera : section->mOlimarCamera;
}

void p2_coop_movie_begin(void)
{
	if (!gP2CoopSplit || !story()) return;
	Game::BaseGameSection* section = Game::gameSystem->getSection();
	section->setPlayerMode(sFocus);
	section->setCamController();
}

Controller* p2_coop_menu_pad(Game::SingleGameSection* section)
{
	return sMenuPort == 1 && p2_coop_active() ? section->mControllerP2 : section->mControllerP1;
}

Controller* p2_coop_start_pad(Game::SingleGameSection* section)
{
	// Player 1's START wins when both press it. The menu is theirs once it is open (p2_coop_menu_from).
	const bool two = p2_coop_active() && section->mControllerP2->getButtonDown() & Controller::PRESS_START
	              && !(section->mControllerP1->getButtonDown() & Controller::PRESS_START);
	sStartPort = two ? 1 : 0;
	return two ? section->mControllerP2 : section->mControllerP1;
}

void p2_coop_start_opened(void) { sMenuPort = sStartPort; }

// The section, as story mode has it.
static Game::SingleGameSection* section_of() { return static_cast<Game::SingleGameSection*>(Game::gameSystem->getSection()); }

void p2_coop_menu_from(int naviIdx)
{
	if (!p2_coop_active()) {
		sMenuPort = 0;
		return;
	}
	if (section_of()->mOpenMenuFlags) return; // both pressed A: the menu that is open stays with its opener
	sMenuPort = naviIdx == NAVIID_Louie && Game::naviMgr->getAt(naviIdx)->mController1 != section_of()->mControllerP1 ? 1 : 0;
	// The states set the pad only while no cave menu is open.
	Screen::gGame2DMgr->setGamePad(p2_coop_menu_pad(section_of()));
}

void p2_coop_hud(og::Screen::PikminCounter* counter1, og::Screen::PikminCounter* counter2, og::Screen::NaviLifeGauge* gauge1,
                 og::Screen::DopingScreen* sprays, og::Screen::DataGame& game, og::Screen::DataNavi& olimar,
                 og::Screen::DataNavi& louie)
{
	const bool split = gP2CoopSplit && story();
	const f32 half   = split ? kHalfScreen : 0.0f;
	gauge1->setXY(0.0f, -half);
	sprays->setXY(0.0f, split ? kSprayShift : 0.0f); // shared by both players; clear of the line between the halves
	counter1->setXY(0.0f, -half);
	if (!split) {
		counter1->hide();
		return;
	}
	counter1->show();
	if (!og::newScreen::checkMovieActive()) {
		counter1->setParam(game, olimar);
		counter2->setParam(game, louie);
	}
}

void p2_coop_hud_floor(og::Screen::PikminCounter* counter1, bool finalFloor)
{
	J2DPane* floor = og::Screen::TagSearch(counter1, MC64('Pchika', 0x506368696B61));
	J2DPane* last  = og::Screen::TagSearch(counter1, MC64('Nfinalf', 0x4E66696E616C66));
	finalFloor ? floor->hide() : floor->show();
	finalFloor ? last->show() : last->hide();
}

Game::Navi* p2_coop_partner(int naviIdx)
{
	return gP2CoopSplit && story() ? Game::naviMgr->getAt(1 - naviIdx) : nullptr;
}

int p2_coop_enters_cave(Game::Piki* piki, Game::Creature* cave)
{
	if (!gP2CoopSplit || !story() || piki->mNavi == nullptr || cave == nullptr) return 0;
	Vector3f cavePos = cave->getPosition();
	Vector3f naviPos = piki->mNavi->getPosition();
	return cavePos.sqrDistance2D(naviPos) < kCaveCompanyRange * kCaveCompanyRange ? 1 : 0;
}
