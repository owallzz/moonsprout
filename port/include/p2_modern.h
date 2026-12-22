// Modern Controls (docs/launcher/SETTINGS.md 6, PORT_PLAN.md P1): optional gameplay changes in the
// style of later Pikmin games. Each one is a flag in gP2Config (game.* settings, Net::Synced), off by
// default. Game code calls these only from same-line PC_ONLY / PC_SWITCH edits, and every function
// does nothing (or returns the stock value) while its flag is off, so the original game is unchanged.
//
// Everything here runs in the simulation on every peer of an online game: the same inputs and the
// same (synced) flags must give the same result, so no host state, clocks or libm.
//
// Included by p2_host.h, so every C++ game file sees it through types.h.
#pragma once
#ifdef __cplusplus

namespace Game {
struct Creature;
struct FakePiki;
struct Navi;
struct Piki;
} // namespace Game
struct PADStatus;

// ---- Fast Pluck (game.fastPluck): port/game/modern/fast_pluck.cpp ----
// FakePiki::updateWalkAnimation: playback speed (frames a second) of a motion that is not a walk
// cycle. 30, or 60 for a captain pulling a sprout and for the Pikmin coming out of the ground.
float p2_modern_motion_speed(Game::FakePiki* who, int anim);
// NaviNukuState::onKeyEvent, end of a pull: true to go straight on to the next sprout because A is
// still held (the original only goes on when A was tapped again during the pull).
bool p2_modern_keep_plucking(Game::Navi* navi);

// ---- Blues Only in Water (game.bluesOnlyInWater): port/game/modern/water.cpp ----
bool p2_modern_can_swim(Game::Piki* piki);
// The floor under (x, z) near height y, platforms included; and whether a Pikmin there is in water.
float p2_modern_floor(float x, float y, float z);
// (or less than `above` over it)
bool p2_modern_floor_in_water(float x, float y, float z, float above = 0.0f);
// NaviThrowState::onKeyEvent: true when the throw would put a Pikmin that drowns into water.
bool p2_modern_throw_into_water(Game::Navi* navi, Game::Piki* piki);
// NaviThrowWaitState::exec with A up: throw, keep the Pikmin in hand, or put it back in the group.
// *held (the state's) remembers a refused throw.
enum { P2_THROW_GO, P2_THROW_HOLD, P2_THROW_PUT_BACK };
int p2_modern_throw_release(Game::Navi* navi, Game::Piki* piki, unsigned char* held);
// The same, before a D-pad swap: true when the one in hand would be put down in water.
bool p2_modern_keep_in_hand(Game::Navi* navi, Game::Piki* piki);
// Piki::update, after its state: stops one in the group from walking into water.
void p2_modern_keep_dry(Game::Piki* piki);

// ---- Jobs handed out by the Modern Controls: port/game/modern/jobs.cpp ----
// The job (PikiAI::ACT_*) a Pikmin can do with a target and how far off it is, or ACT_NULL.
int p2_modern_job_for(Game::Piki* piki, Game::Creature* target, float* distance);
bool p2_modern_start_job(Game::Piki* piki, int job, Game::Creature* target);
bool p2_modern_path_clear(Game::Piki* piki, Game::Creature* target, float distance);

// ---- Task Chaining (game.taskChaining): port/game/modern/task_chain.cpp ----
// Kept in every Pikmin (Piki::mP2Chain).
struct P2ChainState {
	unsigned char mJob;     // the kind of job that ended last
	unsigned char mWalking; // on the way to one found by chaining
	int mTicks;             // since the last look at whether it gets anywhere
	unsigned mUntil;        // GameSystem frame the search ends; 0 = none
	float mDistance;        // to the job, and where it set off from
	float mStartX, mStartZ;
	float mLastX, mLastZ;
};
// Brain::exec, before the game looks for another job itself.
void p2_modern_job_ended(Game::Piki* piki, int job, bool success);
// Piki::checkInvokeAI, when the game found nothing near: the job to start and its target, else `action`.
int p2_modern_next_job(Game::Piki* piki, int action, Game::Creature** target);
// Brain::exec: true to give up a job the Pikmin cannot get to.
bool p2_modern_chain_stuck(Game::Piki* piki);

// ---- Swarm to Cursor, Lock-On and Charge (game.swarmToCursor, game.lockOn): port/game/modern/command.cpp ----
// Pad button bits the original game never uses.
#define P2_PAD_SWARM   0x2000
#define P2_PAD_LOCK_ON 0x4000
// Host side (port/launcher/modern_input_host.cpp): the ones held on `port` (1 swarm, 2 lock-on).
// *taken: the GameCube buttons those controller buttons are bound to.
extern "C" int p2_host_modern_buttons(int port, int swarm, int lockOn, unsigned short* taken);
// JUTGamePad::read, before the netplay exchange: puts them in the pad state.
extern "C" void p2_game_modern_pad(struct PADStatus* status);
// Navi::makeCStick: true while the group is sent to the cursor; the direction to it from the captain.
bool p2_modern_swarm(Game::Navi* navi, float* dirX, float* dirZ);
// Navi::makeVelocity, once a tick: handles the button; true with the cursor's offset while locked on.
bool p2_modern_lock_offset(Game::Navi* navi, float* offsetX, float* offsetZ);
bool p2_modern_locked(Game::Navi* navi);
void p2_modern_lock_reset(Game::Navi* navi);

// ---- Scripted checks (MPPM_MODERN_TEST): port/game/modern/modern_test.cpp ----
// From the story smoke test's pad hook while an area or cave is in play: 1 once a check has taken
// over the input.
extern "C" int p2_modern_test_pad(struct PADStatus* status);

#endif // __cplusplus
