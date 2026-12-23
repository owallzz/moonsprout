// 2-Player Battle arenas added by a mod: the game side of p2_vs_arenas.h.
#include "Game/Cave/RandMapMgr.h"
#include "Game/Cave/RandMapUnit.h"
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "Game/gameStages.h"
#include "p2_vs_arenas.h"

#include <cstdio>
#include <cstdlib>

extern "C" void p2_vs_arenas_append(void* sectionPtr)
{
	Game::VsGameSection* section = (Game::VsGameSection*)sectionPtr;
	const int count              = p2_vs_arena_count();
	if (count == 0 || section->mVsStageList == nullptr) {
		return;
	}
	// The same allocation rule as StageList::read.
	bool halted = Game::gameSystem ? Game::gameSystem->mSection->disableAllocHalt() : true;
	for (int i = 0; i < count; i++) {
		const P2VsArena* arena        = p2_vs_arena(i);
		Game::VsGame::StageData* data = new Game::VsGame::StageData;
		snprintf(data->mCaveInfoFilename, sizeof(data->mCaveInfoFilename), "%s", arena->cave);
		snprintf(data->mStageLayoutFilePath, sizeof(data->mStageLayoutFilePath), "%s", arena->layout);
		// Three leaf Pikmin each, as on every stage of the disc: the handicaps are counted from 3.
		data->mPikiContainer.getCount(Game::Blue, Game::Leaf) = 3;
		data->mPikiContainer.getCount(Game::Red, Game::Leaf)  = 3;
		data->mTimeLimit                                      = (f32)arena->seconds;
		data->mStartNumBitter                                 = arena->bitter;
		data->mStartNumSpicy                                  = arena->spicy;
		data->mIndex2D                                        = P2_VS_DISC_COURSES + i;
		data->mStartNumYellowMarbles                          = arena->marbles;
		section->mVsStageList->mStageData.add(data);
	}
	if (Game::gameSystem && halted) {
		Game::gameSystem->mSection->enableAllocHalt();
	}
}

extern "C" const char* p2_vs_arena_message(uint32_t message, uint32_t variant)
{
	if (message != P2_VS_NAME_MESSAGE || variant >= (uint32_t)p2_vs_arena_count()) {
		return nullptr;
	}
	return p2_vs_arena((int)variant)->name;
}

extern "C" uint64_t p2_vs_arena_name_id(int course)
{
	const int i = course - P2_VS_DISC_COURSES;
	if (i < 0 || i >= p2_vs_arena_count()) {
		return 0;
	}
	return 0x393939305F3030ull + (uint64_t)(i / 10) * 0x100 + (uint64_t)(i % 10); // "9990_00"
}

extern "C" int p2_vs_arena_from_cave_id(uint32_t caveId)
{
	const int tens = (int)((caveId >> 8) & 0xFF) - '0', ones = (int)(caveId & 0xFF) - '0';
	if (caveId >> 16 != (('v' << 8) | 's') || tens < 0 || tens > 9 || ones < 0 || ones > 9) {
		return -1;
	}
	const int i = tens * 10 + ones - P2_VS_DISC_COURSES;
	return i >= 0 && i < p2_vs_arena_count() ? i : -1;
}

static bool is_arena(const Game::VsGameSection* section)
{
	return section->mVsStageData != nullptr && section->mVsStageData->mIndex2D >= P2_VS_DISC_COURSES;
}

extern "C" void p2_vs_arena_layout(void* sectionPtr, void* editPtr)
{
	if (!is_arena((Game::VsGameSection*)sectionPtr)) {
		return;
	}
	Game::Cave::EditMapUnit* edit = (Game::Cave::EditMapUnit*)editPtr;
	if (edit->mEditNum == -1 && edit->mEditCount > 0) {
		edit->mEditNum = -128; // what EditMapUnit::read leaves: the layout by its chance
	}
	if (edit->mChanceOfUse >= 1.0f) {
		edit->mChanceOfUse = 2.0f;
	}
}

// The pieces of the layout that are not in the arena's unit list, which the game skips silently.
static int missing_pieces(Game::Cave::MapUnitGenerator* generator, const Game::Cave::EditMapUnit* edit)
{
	int missing = 0;
	for (int layout = 0; layout < edit->mEditCount; layout++) {
		for (int i = 0; i < edit->mUnitCounts[layout]; i++) {
			bool found = false;
			FOREACH_NODE(Game::Cave::MapNode, generator->mMemMapList->mChild, node)
			{
				found = found || strcmp(node->getUnitName(), edit->mUnitNames[layout][i]) == 0;
			}
			if (!found) {
				std::printf("mppm: battle map: no piece called %s\n", edit->mUnitNames[layout][i]);
				missing++;
			}
		}
	}
	return missing;
}

extern "C" void p2_vs_map_built(void* generatorPtr)
{
	Game::Cave::MapUnitGenerator* generator = (Game::Cave::MapUnitGenerator*)generatorPtr;
	if (Game::gameSystem == nullptr || !Game::gameSystem->isVersusMode()) {
		return;
	}
	Game::VsGameSection* section    = (Game::VsGameSection*)Game::gameSystem->mSection;
	const Game::Cave::EditMapUnit* edit = generator->mEditMapUnit;
	const bool log                  = std::getenv("MPPM_BATTLE_MAP_LOG") != nullptr;
	int pieces                      = 0;
	FOREACH_NODE(Game::Cave::MapNode, generator->mPlacedMapNodes->mChild, node)
	{
		pieces++;
		if (log) {
			std::printf("mppm: battle map piece: %s %d %d %d\n", node->getUnitName(), node->getDirection(), node->getNodeOffsetX(),
			            node->getNodeOffsetY());
		}
	}
	std::printf("mppm: battle map: stage %d cave=%s layout=%s pieces=%d\n", section->mVsStageNum, section->mCaveInfoFilename,
	            edit ? section->mEditFilename : "random", pieces);
	std::fflush(stdout);
	if (edit != nullptr && is_arena(section) && missing_pieces(generator, edit) > 0) {
		JUT_PANICLINE(1, "The Battle arena %s uses map pieces that its cave file doesn't have.\n", section->mEditFilename);
	}
}
