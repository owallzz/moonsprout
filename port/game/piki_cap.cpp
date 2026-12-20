// The Pikmin cap (cheat.pikminLimit, docs/launcher/SETTINGS.md 7). In the PC build MAX_PIKI_COUNT
// (include/Game/Piki.h) reads gP2PikiCap instead of the constant 100. The value is latched as a game
// section sets up its Pikmin managers (BaseGameSection::setupFixMemory_dvdload, the Piklopedia), so
// the managers' sizes and the spawn checks always agree within one area; a change from the menu
// applies from the next area. Fixed buffers that can hold every Pikmin are sized MAX_PIKI_ARRAY,
// the highest cap the setting allows.

#include "types.h"
#include "Game/Piki.h"

extern "C" int gP2PikiCap = 100;

extern "C" int p2_game_latch_piki_cap(void)
{
	int cap = gP2Config.pikminLimit;
	if (cap < 100) {
		cap = 100;
	}
	if (cap > P2_MAX_PIKI_CEIL) {
		cap = P2_MAX_PIKI_CEIL;
	}
	gP2PikiCap = cap;
	return cap;
}
