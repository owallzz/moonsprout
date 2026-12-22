// 2-Player Battle arenas added by a mod: the game side of p2_vs_arenas.h.
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "Game/gameStages.h"
#include "p2_vs_arenas.h"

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
