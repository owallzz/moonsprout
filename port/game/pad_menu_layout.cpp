// Xbox face buttons in the game's own menus. Aurora's Xbox defaults follow the GameCube layout
// for play: the west X button is the GameCube B (whistle) and the east B button is the GameCube X
// (dismiss). The game's menus back out with the GameCube B, which put Back on the Xbox X. While a
// menu is on screen this swaps the two on those pads, so the button printed "B" backs out; in the
// field nothing changes and X still whistles.
//
// A button held across a switch (B pressed to close the pause menu, still down as play resumes)
// would turn into the other GameCube button and press it; it is held back until released.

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

constexpr u16 kSwapButtons = PAD_BUTTON_B | PAD_BUTTON_X;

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

u16 swap_b_x(u16 buttons)
{
	const u16 b = buttons & PAD_BUTTON_B;
	const u16 x = buttons & PAD_BUTTON_X;
	return static_cast<u16>((buttons & ~kSwapButtons) | (b ? PAD_BUTTON_X : 0) | (x ? PAD_BUTTON_B : 0));
}

} // namespace

extern "C" void p2_game_pad_menu_layout(struct PADStatus* status)
{
	const unsigned ports = p2_host_xbox_face_ports();
	const bool menu      = ports != 0 && (!in_field() || field_menu_open());

	for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
		PADStatus& pad      = status[port];
		const bool swapped = menu && (ports & (1u << port)) != 0;
		if (pad.err != PAD_ERR_NONE) {
			sMenuLayout[port] = swapped;
			sHeldBack[port]   = 0;
			continue;
		}

		u16 buttons = swapped ? swap_b_x(pad.button) : pad.button;
		if (swapped != sMenuLayout[port]) {
			sMenuLayout[port] = swapped;
			sHeldBack[port]   = buttons & kSwapButtons;
		}
		sHeldBack[port] &= buttons; // released buttons count again
		pad.button = static_cast<u16>(buttons & ~sHeldBack[port]);
	}
}
