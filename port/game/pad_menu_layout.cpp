// Menu Confirm and Menu Back in the game's own menus (SETTINGS.md 4; the mapping itself is in
// port/launcher/menu_buttons.cpp). While a menu is on screen the face buttons are reordered so the
// chosen buttons read as GameCube A and B: by default the Xbox B backs out, though Aurora's Xbox
// defaults put the GameCube B (whistle) on X. In the field nothing changes and X still whistles.
//
// A button held across a switch (B pressed to close the pause menu, still down as play resumes)
// would turn into another GameCube button and press it; it is held back until released.

#include "GameFlow.h"
#include "RootMenuSection.h"
#include "System.h"
#include "Dolphin/pad.h"
#include "Game/SingleGame.h"
#include "Game/SingleGameSection.h"
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "Screen/Game2DMgr.h"
#include "Screen/screenMgr.h"

#include "p2_host.h"
#include "p2_vtable.h"

P2_VTABLE(_ZTVN4Game17SingleGameSectionE, "??_7SingleGameSection@Game@@6B@")
P2_VTABLE(_ZTVN4Game13VsGameSectionE, "??_7VsGameSection@Game@@6B@")

namespace {

bool sMenuLayout[PAD_MAX_CONTROLLERS];
u16 sHeldBack[PAD_MAX_CONTROLLERS];

// 1 while the captains are in the field: the ground or a cave in story mode, or a 2-Player Battle
// or Challenge Mode level. Everything else (title, file select, world map, results, Piklopedia)
// is a menu.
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

// In the field: a menu screen over play (pause, Onion, ship, cave entry and exit, saving).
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
	case SCENE_SAVE:
	case SCENE_ZUKAN_ENEMY:
	case SCENE_ZUKAN_ITEM:
		return true;
	default:
		return false;
	}
}

} // namespace

extern "C" void p2_game_pad_menu_layout(struct PADStatus* status)
{
	const bool menu = !in_field() || field_menu_open();

	for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
		PADStatus& pad = status[port];
		if (pad.err != PAD_ERR_NONE) {
			sMenuLayout[port] = menu;
			sHeldBack[port]   = 0;
			continue;
		}

		const u16 raw    = pad.button;
		const u16 mapped = p2_host_menu_buttons(port, raw);
		const u16 now    = menu ? mapped : raw;
		if (menu != sMenuLayout[port]) {
			// A bit the same held buttons did not give a frame ago would be a new press.
			const u16 before  = sMenuLayout[port] ? mapped : raw;
			sMenuLayout[port] = menu;
			sHeldBack[port]   = now & ~before;
		}
		sHeldBack[port] &= now; // released buttons count again
		pad.button = static_cast<u16>(now & ~sHeldBack[port]);
	}
}
