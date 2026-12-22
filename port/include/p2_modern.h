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
struct FakePiki;
struct Navi;
} // namespace Game

// ---- Fast Pluck (game.fastPluck): port/game/modern/fast_pluck.cpp ----
// FakePiki::updateWalkAnimation: playback speed (frames a second) of a motion that is not a walk
// cycle. 30, or 60 for a captain pulling a sprout and for the Pikmin coming out of the ground.
float p2_modern_motion_speed(Game::FakePiki* who, int anim);
// NaviNukuState::onKeyEvent, end of a pull: true to go straight on to the next sprout because A is
// still held (the original only goes on when A was tapped again during the pull).
bool p2_modern_keep_plucking(Game::Navi* navi);

// ---- Scripted checks (MPPM_MODERN_TEST): port/game/modern/modern_test.cpp ----
// From the story smoke test's pad hook while an area or cave is in play: 1 once a check has taken
// over the input.
struct PADStatus;
extern "C" int p2_modern_test_pad(struct PADStatus* status);

#endif // __cplusplus
