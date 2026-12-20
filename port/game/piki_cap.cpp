// The Pikmin cap (cheat.pikminLimit, docs/launcher/SETTINGS.md 7). In the PC build MAX_PIKI_COUNT
// (include/Game/Piki.h) reads gP2PikiCap instead of the constant 100. The value is latched once per
// game section, in BaseGameSection::setupFixMemory_dvdload, before PikiMgr's ModelMgr is made; every
// later pool (pikiMgr->alloc, the sprouts, each captain's CPlate, also in the Piklopedia, which runs
// inside the story section) reads the same value, so the pools and the spawn checks always agree. A
// change from the menu applies the next time a game is started from the title screen. Fixed buffers
// that can hold every Pikmin are sized MAX_PIKI_ARRAY, the highest cap the setting allows.

#include "types.h"
#include "Game/Piki.h"
#include "Game/gamePlayData.h"
#include "Game/Entities/ItemPikihead.h"
#include "stream.h"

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

// Sprouts in the generator cache (the buried Pikmin an area keeps between visits, saved on the card).
// The cache keeps at most the stock 100 per area: what it holds stays loadable at any cap, by the
// stock game and within GENERATOR_CACHE_HEAP_SIZE. Sprouts past that, and any cached sprout the
// sprout pool or the cap cannot take back on load, go to the Onion with their leaf, flower or bud,
// as SingleGameSection::createFallPikmins does with Pikmin that do not fit on a cave floor.
namespace {
void to_onion(int color, int headType)
{
	if (color < Game::Blue || color > Game::LastStoredPikiColor || headType < Game::Leaf || headType > Game::MaxHappaStage) {
		return;
	}
	Game::playData->mPikiContainer.getCount(color, headType)++;
}
} // namespace

extern "C" int p2_game_sprout_to_onion(void* item, int cachedCount)
{
	if (cachedCount < 100) {
		return 0;
	}
	Game::ItemPikihead::Item* sprout = static_cast<Game::ItemPikihead::Item*>(item);
	to_onion(sprout->mColor, sprout->mHeadType);
	return 1;
}

extern "C" void p2_game_cached_sprout_to_onion(void* stream)
{
	Stream& input = *static_cast<Stream*>(stream);
	u8 status     = input.readByte(); // as ItemPikihead::Item::cacheLoad reads it
	Vector3f position;
	position.read(input);
	to_onion(status & 0xF, status >> 4);
}
