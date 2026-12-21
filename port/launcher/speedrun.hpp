#pragma once
// The in-game speedrun timer (interface.speedrunTimer, docs/launcher/SPEEDRUN.md): reads the story
// state from the game each frame, keeps the run clock and the personal best
// (<user data>/speedrun*.json). The rules themselves are in speedrun_core.hpp; the overlay draws it.
// Off by default, and read-only towards the game: it never changes how the game plays. The rest of
// the kit lives here too, each part off by default: the set seed for cave layouts
// (p2_host_cave_seed), the Vanilla Rules mode (settings lock, separate saves via
// p2_host_card_setup) and the LiveSplit feed (livesplit.hpp).

#include "speedrun_core.hpp"

#include <string>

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
// The personal best file in use: speedrun.json, speedrun-vanilla.json (Vanilla Rules mode) or
// speedrun-seed-<8 hex digits>.json (a set seed). Each kind of run keeps its own best.
std::string best_file_name();

// The disc is open and the game boots next (launcher::on_disc_opened): enters the Vanilla Rules
// mode when interface.speedrunVanilla is on (offline only) and starts following the set seed.
void on_game_boot();
// Vanilla Rules mode is on for this boot: gameplay settings locked, saves in <user data>/speedrun/.
bool vanilla_mode();
// <user data>/speedrun: where Vanilla Rules mode keeps its memory card.
std::string vanilla_card_dir_utf8();

void shutdown();

} // namespace mppm::speedrun
