#pragma once
// Seeded randomizer (docs/RANDOMIZER.md): the other game files the randomizer reads, all from the
// player's disc at run time: stages.txt (which caves each area has), the cave unit lists
// (user/Mukki/mapunits/units/*.txt) and each unit's texts.szs (layout.txt: where things can spawn;
// waterbox.txt: water).

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace mppm::rando {

// One CaveOtakara entry of stages.txt (src/plugProjectKandoU/gameStages.cpp CourseInfo::read).
struct StageCave {
	int course = 0;        // 0 Valley of Repose, 1 Awakening Wood, 2 Perplexing Pool, 3 Wistful Wild
	int index  = 0;        // position in the course's list
	std::string id;        // "t_01"
	int treasures = 0;     // the count the game shows for the cave
	std::string file;      // caveinfo file name, "tutorial_1.txt"
};

struct Course {
	std::string name;      // "tutorial"
	std::vector<StageCave> caves;
};

std::optional<std::vector<Course>> parse_stages(const std::string& text, std::string* error = nullptr);

// The story caves: courses 0-3, without the test entries (id "test", or a file named caveinfo.txt;
// Perplexing Pool's fifth entry and the like). Challenge mode caves are not in stages.txt.
std::vector<StageCave> story_caves(const std::vector<Course>& courses);

// A unit of a unit list: its folder under user/Mukki/mapunits/arc/ and its room type
// (0 cap/alcove, 1 room, 2 corridor).
struct UnitRef {
	std::string folder;
	int roomType = 0;
};

// Parses a unit list (units/*.txt): count, then per unit version, folder, dX dZ, room type, ...
// Only the folder and room type are kept; the rest of each block is skipped by its own counts.
std::optional<std::vector<UnitRef>> parse_unit_list(const std::string& text, std::string* error = nullptr);

// Spawn types a layout.txt offers (bit N = BaseGen type N: 0 easy enemy, 1 hard enemy, 2 treasure,
// 4 hole/geyser, 6 plant, 7 start, 8 special enemy).
std::optional<uint32_t> parse_layout_spawns(const std::string& text);

// Water boxes in a waterbox.txt ("type", then a node with the count). 0 when the file is empty,
// nullopt when it cannot be read.
std::optional<int> parse_waterbox_count(const std::string& text);

// One file out of a RARC archive (Yaz0-compressed or not), by name anywhere in the archive
// (case-insensitive). nullopt when it is not there or the archive is damaged.
// readable (if given) is false when the archive or that entry cannot be read, true when it can or the
// file simply is not there.
std::optional<std::string> archive_file(const std::vector<uint8_t>& archive, const std::string& name,
                                        bool* readable = nullptr);

// What the randomizer needs to know about a unit list (a floor's f008).
struct UnitSetInfo {
	bool known    = false; // every unit's texts were read
	uint32_t spawns = 0;   // union of parse_layout_spawns over its units
	bool caps     = false; // has a cap (alcove) unit
	bool water    = false; // a unit has a water box
};

// Builds the info of one unit list. `readTexts(folder)` returns the bytes of
// user/Mukki/mapunits/arc/<folder>/texts.szs, or nullopt; any missing or damaged unit leaves the
// result unknown (that floor's layout then stays where it is).
UnitSetInfo unit_set_info(const std::string& unitList,
                          const std::function<std::optional<std::vector<uint8_t>>(const std::string&)>& readTexts);

} // namespace mppm::rando
