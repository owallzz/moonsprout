#pragma once
// The in-game speedrun timer (interface.speedrunTimer, docs/launcher/SPEEDRUN.md): reads the story
// state from the game each frame, keeps the run clock and the personal best
// (<user data>/speedrun.json). The rules themselves are in speedrun_core.hpp; the overlay draws it.
// Off by default, and read-only towards the game: it never changes how the game plays.

#include "speedrun_core.hpp"

namespace mppm::speedrun {

// interface.speedrunTimer.
bool enabled();

// Once per frame from the overlay (the game thread once the game has booted).
void update();

const Timer& timer();
// The run clock now: wall time minus the time the port held the game.
Ms now();

// Forgets the personal best (Settings > Interface > Clear Personal Best). Returns false if the
// file could not be removed.
bool clear_best();
bool has_best();

} // namespace mppm::speedrun
