// Challenge Mode courses from mods (p2_course.h), game side: the state (open, cleared, records) of a
// replaced course. It is kept apart from the player's save, so the disc's own course keeps its record
// and its flags. Host-only file, built into the game library (not in the matching build).
#include "Game/Data.h"
#include "p2_host.h"

#include <new>

namespace {

typedef Game::PlayChallengeGameData::CourseState CourseState;

const int kCourses = 30; // CHALLENGE_COURSE_COUNT
const int kRanks   = 3;  // CourseState's constructor

alignas(CourseState) unsigned char sStorage[kCourses][sizeof(CourseState)];
int sScores[kCourses][2][kRanks];
bool sMade[kCourses];

} // namespace

extern "C" void* p2_course_state(int index)
{
	if (!p2_course_replaced(index)) return nullptr;
	CourseState* state = reinterpret_cast<CourseState*>(sStorage[index]);
	if (!sMade[index]) {
		sMade[index] = true;
		new (state) CourseState;
		for (int i = 0; i < 2; i++) {
			// The constructor's arrays are in whichever game heap is current; that heap does not live
			// as long as this state.
			delete[] state->mHighscores[i].mScores;
			state->mHighscores[i].mScores     = sScores[index][i];
			state->mHighscores[i].mScoreCount = kRanks;
		}
		state->clear();
		// Open, and not "just opened": that would play the unlock animation on every start.
		state->mFlags.set(CourseState::CSF_IsOpen);
		state->mFlags.set(CourseState::CSF_WasOpen);
	}
	return state;
}
