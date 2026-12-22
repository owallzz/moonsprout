#pragma once
// 2-Player Battle arenas added by a mod (docs/mods/README.md, "Adding Battle arenas"): the list file
// /user/mppm/vs/arenas.json. Its arenas come after the stages of the disc's own list
// (/user/Abe/vs/stages.txt), which keeps its limit of 10. Pure: no Aurora, SDL or p2_net.

#include "p2_mods.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::mods::pure {

inline constexpr const char* kArenaListKey = "/user/mppm/vs/arenas.json"; // normalized key
constexpr size_t kMaxArenas        = 16;
constexpr size_t kMaxArenaListSize = 64u << 10;

// One arena. The files are names in the folders the game reads them from.
struct Arena {
	std::string name;    // letters, spaces and ' & ! ? - only: the title card font has nothing else
	std::string cave;    // user/Mukki/mapunits/caveinfo/<cave>
	std::string layout;  // user/Abe/vs/<layout>
	std::string picture; // user/mppm/vs/<picture>, "" = none
	int spicy   = 2;     // sprays each captain starts with
	int bitter  = 2;
	int marbles = 7;     // yellow marbles, 1..7
	int seconds = 0;     // time limit, 0 = none
};

struct ArenaList {
	std::vector<Arena> arenas; // empty when there is an error
	std::vector<std::string> errors; // plain sentences
};
ArenaList parse_arenas(std::string_view json);

// The disc paths of an arena's files.
std::string arena_cave_path(const Arena& a);
std::string arena_layout_path(const Arena& a);
std::string arena_picture_path(const Arena& a); // "" when it has no picture

// A stage select picture: a GameCube .bti texture (big-endian header, one CMPR image right after it).
// "" when it is usable, else one sentence.
std::string check_picture(const uint8_t* data, size_t size);

} // namespace mppm::mods::pure
