#pragma once
// Challenge Mode courses from mods (docs/mods/README.md section 13). A mod ships
// files/user/mppm/challenge/course_NN.json (NN = 01 to 30) and that course of the Challenge list
// becomes the mod's own. The mod does not need a copy of the disc's stages.txt: the new block is put
// into the player's own list when the game starts. Pure: no Aurora, SDL or game headers.

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::mods::pure {

constexpr int kCourseSlots        = 30; // CHALLENGE_COURSE_COUNT
constexpr int kCourseMaxFloors    = 100; // TChallengeSelect::setInfo asserts at most 100
constexpr int kCoursePikiColors   = 7;  // PikiContainer: blue, red, yellow, purple, white, bulbmin, carrot
constexpr const char* kCourseList = "/user/Matoba/challenge/stages.txt";
constexpr const char* kCourseCaveDir = "/user/Mukki/mapunits/caveinfo/";

struct Course {
	std::string name;                                             // shown instead of the stock course name
	std::string cave;                                             // caveinfo file name
	std::array<std::array<int, 3>, kCoursePikiColors> pikmin{};   // [color][leaf, bud, flower]
	int bitterSprays = 0;
	int spicySprays  = 0;
	std::vector<double> floorSeconds; // one per floor
};

// The key of course NN's file: "/user/mppm/challenge/course_05.json".
std::string course_key(int number);

// The course number (1..30) of a mod file key, 0 for a course_*.json with a bad number, -1 for any
// other file.
int course_number(std::string_view key);

// Parses a course file. nullopt with one sentence in *error when something is wrong. Never throws.
std::optional<Course> parse_course(std::string_view json, std::string* error);

// Puts `course` into the Challenge list `list` (the text of stages.txt) as course `number` (1-based).
// The rest of the list stays byte for byte. *nameIndex gets the block's "2d index", which picks the
// course's name (message 4900 + index); the new block keeps it. nullopt with *error on failure.
std::optional<std::string> splice_course(std::string_view list, int number, const Course& course, int* nameIndex,
                                         std::string* error);

// The number of floors a caveinfo file declares ({c000}), 0 when it cannot be read.
int cave_floors(std::string_view caveinfo);

} // namespace mppm::mods::pure
