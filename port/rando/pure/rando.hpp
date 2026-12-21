#pragma once
// Seeded randomizer (docs/RANDOMIZER.md): the shuffles, the completability check and the spoiler
// log. Pure: no Aurora, SDL or game headers. The game side (port/rando/rando.cpp) reads the files
// from the disc, calls randomize() and serves the result through the DVD overlay.

#include "caveinfo.hpp"
#include "gamedata.hpp"
#include "permalink.hpp"

#include <map>
#include <optional>
#include <set>
#include <set>
#include <string>
#include <vector>

namespace mppm::rando {

// Floor parameters that belong to a layout and move with it: unit list, lighting, sky box, room
// count, corridor ratio, floor material (sounds) and the hidden-floor flag of toy-box units.
extern const char* const kLayoutParams[7];

struct Input {
	std::vector<Course> courses;                       // stages.txt
	std::map<std::string, std::string> caveinfo;       // story cave file name -> text
	std::map<std::string, UnitSetInfo> unitSets;       // unit list file (f008) -> what it offers
	// The game's enemy names (gEnemyInfo), to tell "Enemy_treasure" carriers from enemies whose own
	// name has an underscore. Empty: every name with an underscore counts as a carrier.
	std::set<std::string> enemyNames;
};

// Where a floor is.
struct FloorRef {
	std::string file;  // caveinfo file
	size_t floor = 0;  // FloorInfo index
	bool operator<(const FloorRef& o) const { return file != o.file ? file < o.file : floor < o.floor; }
	bool operator==(const FloorRef&) const = default;
};

struct Result {
	std::map<std::string, std::string> files;     // changed caveinfo files: name -> new text
	std::map<FloorRef, FloorRef> layoutFrom;      // floor -> the floor whose layout it now has
	bool onionsSwapped = false;                    // yellow and blue Onions trade places
	std::string spoiler;
};

// Runs the options of `config` on `in`. nullopt (with `error`) when a file does not parse or the
// result fails check(); the game then runs unchanged.
std::optional<Result> randomize(const Input& in, const Config& config, std::string* error = nullptr);

// Whether a TekiInfo/CapInfo enemy name ("$Enemy_treasure") carries a treasure (TekiInfo::read).
bool carries_treasure(std::string name, const std::set<std::string>& enemies);

// The completability check: every rule the randomizer promises, checked again on the written files.
// Returns the broken rules (empty when the result is sound):
//  - every story cave still parses, with the same floors, enemies, gates, caps and treasure counts
//    (so the counts in stages.txt stay right);
//  - each treasure pool (courses 0-2, and Wistful Wild) holds exactly the same treasures, each
//    placed exactly once, so the debt can still be paid before Wistful Wild;
//  - every floor's item maximum (f003) covers its guaranteed treasures;
//  - escape geysers, clogged holes, boss and rest floors stay where they were;
//  - every layout is used once, only on a normal floor that offers the spawn points its enemies
//    and treasures need, and water only in caves that have water in the original game;
//  - the red Onion stays in the Valley of Repose.
std::vector<std::string> check(const Input& in, const Config& config, const Result& result);

// Human names for the four story areas.
const char* course_name(int course);

} // namespace mppm::rando
