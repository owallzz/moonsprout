// Menu Buttons in the game's own menus (docs/launcher/SETTINGS.md 4; the remap and the held-button
// state are host side, port/launcher/controller_layout_host.cpp). This file only tells the host
// whether a menu is on screen, once per pad read.
//
// A "menu" is anything where A confirms and B backs out instead of throwing and whistling: every
// screen outside the field (title, file select, world map, results, Piklopedia), the menu screens
// that open over play, and cutscenes, whose message boxes advance with A and hurry with B.

#include "GameFlow.h"
#include "RootMenuSection.h"
#include "System.h"
#include "Dolphin/pad.h"
#include "Game/MoviePlayer.h"
#include "Game/SingleGame.h"
#include "Game/SingleGameSection.h"
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "Screen/Game2DMgr.h"
#include "Screen/screenMgr.h"
#include "Controller.h"

#include "p2_camera_look.h"
#include "p2_click_throw.h"
#include "p2_host.h"
#include "p2_menu_mouse.h"
#include "p2_pointer_aim.h"
#include "p2_vtable.h"

P2_VTABLE(_ZTVN4Game17SingleGameSectionE, "??_7SingleGameSection@Game@@6B@")
P2_VTABLE(_ZTVN4Game13VsGameSectionE, "??_7VsGameSection@Game@@6B@")

namespace {

// True while the captains are in the field: the ground or a cave in story mode, or a 2-Player
// Battle or Challenge Mode level.
bool in_field()
{
	if (sys == nullptr || sys->mGameFlow == nullptr || sys->mGameFlow->mSection == nullptr) {
		return false;
	}
	Section* current = sys->mGameFlow->mSection->getCurrentSection();
	if (current == nullptr) {
		return false;
	}
	const void* vtable = *reinterpret_cast<void* const*>(current);
	if (vtable == P2_VPTR(_ZTVN4Game17SingleGameSectionE)) {
		Game::SingleGame::State* state = static_cast<Game::SingleGameSection*>(current)->getCurrState();
		if (state == nullptr) {
			return false;
		}
		const int id = state->getCurrStateID();
		return id == Game::SingleGame::SGS_Game || id == Game::SingleGame::SGS_Cave;
	}
	if (vtable == P2_VPTR(_ZTVN4Game13VsGameSectionE)) {
		Game::VsGame::State* state = static_cast<Game::VsGameSection*>(current)->getCurrState();
		return state != nullptr && state->getCurrStateID() == Game::VsGame::VGS_Game;
	}
	return false;
}

// In the field: a screen over play that is read with A and B (pause, Onion, ship, cave entry and
// exit, saving, treasure appraisal, final messages, the Piklopedia, Challenge and 2-Player menus).
bool field_menu_open()
{
	if (Screen::gGame2DMgr == nullptr || Screen::gGame2DMgr->mScreenMgr == nullptr) {
		return false;
	}
	switch (Screen::gGame2DMgr->mScreenMgr->getSceneType()) {
	case SCENE_CONTENA_BLUE:
	case SCENE_CONTENA_RED:
	case SCENE_CONTENA_YELLOW:
	case SCENE_CONTENA_WHITE:
	case SCENE_CONTENA_PURPLE:
	case SCENE_UFO_MENU:
	case SCENE_PAUSE_MENU:
	case SCENE_PAUSE_MENU_DOUKUTU:
	case SCENE_PAUSE_MENU_ITEMS:
	case SCENE_PAUSE_MENU_MAP:
	case SCENE_PAUSE_MENU_VS:
	case SCENE_PAUSE_MENU_CONTROLS:
	case SCENE_CAVE_IN_MENU:
	case SCENE_KANKETU_MENU:
	case SCENE_CAVE_MORE_MENU:
	case SCENE_KANTEI_DEMO:
	case SCENE_SPECIAL_ITEM:
	case SCENE_SAVE:
	case SCENE_FINAL_MSG:
	case SCENE_WORLD_MAP_INFO_WINDOW_0:
	case SCENE_WORLD_MAP_INFO_WINDOW_1:
	case SCENE_ZUKAN_ENEMY:
	case SCENE_ZUKAN_ITEM:
	case SCENE_HIGH_SCORE:
	case SCENE_CHALLENGE_SELECT:
	case SCENE_CHALLENGE_RESULT:
	case SCENE_VS_SELECT:
		return true;
	default:
		return false;
	}
}

// A cutscene playing over the field (its message boxes take A to advance, B to hurry, Start to
// skip). Play is suspended until it ends, so nothing the captains do is affected.
bool cutscene_playing()
{
	return Game::moviePlayer != nullptr && Game::moviePlayer->mDemoState == Game::DEMOSTATE_Playing;
}

} // namespace

extern "C" void p2_game_pad_menu_layout(PADStatus* status)
{
	const bool menu = !in_field() || field_menu_open() || cutscene_playing();
	for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
		PADStatus& pad = status[port];
		const bool connected = pad.err == PAD_ERR_NONE;
		pad.button        = p2_host_menu_pad(port, pad.button, menu ? 1 : 0, connected ? 1 : 0);
	}
	// The thumb that turns the camera (p2_camera_look.h). The host has dropped its motion if this is a menu.
	const int turn = menu ? 0 : p2_host_camera_look();
	if (turn != 0 && status[0].err == PAD_ERR_NONE) {
		status[0].button |= p2look::kFlag;
		status[0].triggerLeft  = p2look::pack(turn);
		status[0].triggerRight = p2look::pack(0);
	}
	// After the remap: the mouse presses the game's own A and B (port/include/p2_menu_mouse.h), on
	// the port that reads the menu: the player who opened a menu over the field (in 2-Player, either
	// one), else Player 1, who drives every other screen.
	int menuPort = 0;
	if (field_menu_open() && Screen::gGame2DMgr->mScreenMgr->mController != nullptr) {
		const int port = Screen::gGame2DMgr->mScreenMgr->mController->getPortNum();
		menuPort       = port >= 0 && port < PAD_MAX_CONTROLLERS ? port : 0;
	}
	p2_game_menu_mouse(status, menu ? 1 : 0, menuPort);
	// And in play a left click is the mouse player's A (p2_click_throw.h).
	const int mousePort = p2_host_mouse_port();
	if (p2_host_click_throw(mousePort, menu ? 0 : 1) != 0 && status[mousePort].err == PAD_ERR_NONE) {
		status[mousePort].button |= PAD_BUTTON_A;
	}
}

// Pointer aim (port/game/pointer_aim.cpp): 1 while the captains are in play, with no menu or
// cutscene over the field.
extern "C" int p2_game_field_play(void)
{
	return in_field() && !field_menu_open() && !cutscene_playing() ? 1 : 0;
}
