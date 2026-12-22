// p2mods_selftest: Challenge Mode courses from mods (port/mods/pure/course.hpp, docs/mods/README.md
// section 13). The Challenge list here is made up; the Boss Rush mod's own files are read from the
// repository.
#include "test.hpp"

#include "pure/course.hpp"
#include "pure/validate.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace mppm::mods;
using namespace mppm::mods::pure;

namespace {

const char* const kGood = R"({"name":"Test Run","cave":"my_cave.txt","pikmin":{"red":[1,2,3],"white":[0,0,4]},
"bitter_sprays":2,"spicy_sprays":1,"floor_seconds":[60,90.5]})";

// One block as in the disc's list: comments, CRLF, a cave name and the numbers.
std::string block(const std::string& cave, int index, int floors)
{
	std::string s = "{\r\n\t4 \t# version {\r\n\t" + cave + "\r\n";
	for (int i = 0; i < 21; i++) s += "\t0 \t# pikmin\r\n";
	s += "\t100.0\r\n\t1\r\n\t2\r\n\t" + std::to_string(floors) + "\r\n\t0\r\n\t" + std::to_string(index) + "\r\n";
	for (int i = 0; i < floors; i++) s += "\t50.0\r\n";
	return s + "}\r\n";
}

std::string error_of(const std::string& json)
{
	std::string error;
	return parse_course(json, &error) ? std::string() : error;
}

std::string replaced(std::string s, const std::string& from, const std::string& to)
{
	const size_t at = s.find(from);
	if (at != std::string::npos) s.replace(at, from.size(), to);
	return s;
}

bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

std::string read_file(const std::filesystem::path& p)
{
	std::ifstream f(p, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(f), {});
}

} // namespace

MODS_TEST(course_keys)
{
	MODS_CHECK_EQ(course_key(5), std::string("/user/mppm/challenge/course_05.json"));
	MODS_CHECK_EQ(course_number("/user/mppm/challenge/course_05.json"), 5);
	MODS_CHECK_EQ(course_number("/user/mppm/challenge/course_30.json"), 30);
	for (const char* bad : {"00", "31", "5", "005", "a1", ""}) {
		MODS_CHECK_EQ(course_number(std::string("/user/mppm/challenge/course_") + bad + ".json"), 0);
	}
	MODS_CHECK_EQ(course_number("/user/mppm/challenge/other.json"), -1);
	MODS_CHECK_EQ(course_number("/user/mppm/challenge/course_.json.txt"), -1);
}

MODS_TEST(course_parse)
{
	std::string error;
	const auto c = parse_course(kGood, &error);
	MODS_CHECK(c.has_value());
	if (!c) return;
	MODS_CHECK_EQ(c->name, std::string("Test Run"));
	MODS_CHECK_EQ(c->cave, std::string("my_cave.txt"));
	MODS_CHECK(c->pikmin[1][0] == 1 && c->pikmin[1][1] == 2 && c->pikmin[1][2] == 3 && c->pikmin[4][2] == 4);
	MODS_CHECK(c->bitterSprays == 2 && c->spicySprays == 1);
	MODS_CHECK(c->floorSeconds.size() == 2 && c->floorSeconds[1] == 90.5);

	const std::string good = kGood;
	MODS_CHECK(contains(error_of("[]"), "not a JSON object"));
	MODS_CHECK(contains(error_of("{"), "not a JSON object"));
	MODS_CHECK(contains(error_of(std::string(100, '[')), "nested too deeply"));
	MODS_CHECK(contains(error_of(std::string(70000, ' ')), "larger than 64 KiB"));
	MODS_CHECK(contains(error_of(replaced(good, "\"cave\"", "\"cavern\"")), "unknown key"));
	MODS_CHECK(contains(error_of(replaced(good, "Test Run", "")), "1 to 32"));
	MODS_CHECK(contains(error_of(replaced(good, "Test Run", std::string(33, 'x'))), "1 to 32"));
	MODS_CHECK(contains(error_of(replaced(good, "Test Run", "a\\u001ab")), "1 to 32"));
	for (const char* cave : {"../x.txt", "a b.txt", "x{.txt", ".txt", "cave.ini", "a#b.txt"}) {
		MODS_CHECK(contains(error_of(replaced(good, "my_cave.txt", cave)), "\"cave\""));
	}
	MODS_CHECK(contains(error_of(replaced(good, "my_cave", std::string(60, 'c'))), "\"cave\""));
	MODS_CHECK(contains(error_of(replaced(good, "\"red\"", "\"green\"")), "unknown color"));
	MODS_CHECK(contains(error_of(replaced(good, "[1,2,3]", "[1,2]")), "three numbers"));
	MODS_CHECK(contains(error_of(replaced(good, "[1,2,3]", "[1,2,-3]")), "0 to 100"));
	MODS_CHECK(contains(error_of(replaced(good, "[1,2,3]", "[1,2,3.5]")), "0 to 100"));
	MODS_CHECK(contains(error_of(replaced(good, "[1,2,3]", "[1,2,94]")), "1 to 100 Pikmin"));
	MODS_CHECK(contains(error_of(replaced(replaced(good, "[1,2,3]", "[0,0,0]"), "[0,0,4]", "[0,0,0]")), "1 to 100 Pikmin"));
	MODS_CHECK(contains(error_of(replaced(good, "\"bitter_sprays\":2", "\"bitter_sprays\":100")), "0 to 99"));
	MODS_CHECK(contains(error_of(replaced(good, "[60,90.5]", "[]")), "floor_seconds"));
	MODS_CHECK(contains(error_of(replaced(good, "[60,90.5]", "[60,0]")), "1 to 9999"));
	MODS_CHECK(contains(error_of(replaced(good, "[60,90.5]", "[60,1e9]")), "1 to 9999"));
	MODS_CHECK(contains(error_of(replaced(good, "[60,90.5]", "[60,\"90\"]")), "1 to 9999"));
}

MODS_TEST(course_splice)
{
	const auto course = parse_course(kGood, nullptr);
	MODS_CHECK(course.has_value());
	if (!course) return;
	const std::string head = "# list {\r\n3 \t# courses\r\n";
	const std::string a = block("a.txt", 7, 1), b = block("b.txt", 11, 2), c = block("c.txt", 2, 3);
	int index = -1;
	std::string error;
	const auto out = splice_course(head + a + b + c, 2, *course, &index, &error);
	MODS_CHECK(out.has_value());
	if (!out) return;
	MODS_CHECK_EQ(index, 11);
	// Everything around the block is untouched.
	MODS_CHECK_EQ(out->substr(0, head.size() + a.size() + 1), head + a + "{");
	MODS_CHECK_EQ(out->substr(out->size() - c.size() - 3), "}\r\n" + c);
	MODS_CHECK(contains(*out, "my_cave.txt") && contains(*out, "\t90.500 ") && !contains(*out, "b.txt"));

	// Reading it back: the same index, so a second mod file for another course can follow.
	const auto twice = splice_course(*out, 2, *course, &index, &error);
	MODS_CHECK(twice && *twice == *out && index == 11);
	MODS_CHECK(splice_course(*out, 3, *course, &index, &error).has_value() && index == 2);

	MODS_CHECK(!splice_course(head + a, 2, *course, &index, &error));
	MODS_CHECK(contains(error, "no such course"));
	MODS_CHECK(!splice_course("", 1, *course, &index, &error));
	MODS_CHECK(!splice_course("1\n{\n4\nx.txt\n1\n}\n", 1, *course, &index, &error));
	MODS_CHECK(contains(error, "could not be read"));
	MODS_CHECK(!splice_course("1\n}\n{\n", 1, *course, &index, &error));
	MODS_CHECK(!splice_course("1\n" + block("a.txt", 30, 1), 1, *course, &index, &error));
	MODS_CHECK(!splice_course("1\n" + block("a.txt", 3, 1).substr(0, 200), 1, *course, &index, &error));
}

MODS_TEST(course_cave_floors)
{
	MODS_CHECK_EQ(cave_floors("# c\n{\n\t{c000} 4 12 \t# floors\n\t{_eof}\n}\n12\n"), 12);
	MODS_CHECK_EQ(cave_floors("{ {_eof} } 3"), 0);
	MODS_CHECK_EQ(cave_floors("{ {c000} 4 x {_eof} }"), 0);
	MODS_CHECK_EQ(cave_floors("{c000} 4"), 0);
	MODS_CHECK_EQ(cave_floors(""), 0);
}

MODS_TEST(course_validator)
{
	const auto errors = [](const std::string& key, const std::string& text) {
		std::vector<Issue> issues;
		validate_file(key, "files" + key, reinterpret_cast<const uint8_t*>(text.data()), text.size(), issues);
		int n = 0;
		for (const Issue& i : issues) n += i.severity == Severity::Error;
		return n;
	};
	MODS_CHECK_EQ(errors("/user/mppm/challenge/course_05.json", kGood), 0);
	MODS_CHECK_EQ(errors("/user/mppm/challenge/course_05.json", "{}"), 1);
	MODS_CHECK_EQ(errors("/user/mppm/challenge/course_31.json", kGood), 1);
	MODS_CHECK_EQ(errors("/user/mppm/other.json", "{}"), 0);
}

// The Boss Rush mod: the course and the cave agree, and every floor has one enemy with The Key.
MODS_TEST(course_boss_rush)
{
	const std::filesystem::path files
	    = std::filesystem::path(__FILE__).parent_path() / "../../port/launcher/res/mods/boss-rush/files/user";
	std::string error;
	const auto course = parse_course(read_file(files / "mppm/challenge/course_05.json"), &error);
	MODS_CHECK_EQ(error, std::string());
	const std::string cave = read_file(files / "Mukki/mapunits/caveinfo/boss_rush.txt");
	MODS_CHECK(course && course->cave == "boss_rush.txt");
	MODS_CHECK_EQ(cave_floors(cave), course ? static_cast<int>(course->floorSeconds.size()) : -1);
	int keys = 0, bossFloors = 0, geysers = 0;
	for (size_t at = 0; (at = cave.find("_key 10", at)) != std::string::npos; at++) keys++;
	for (size_t at = 0; (at = cave.find("{f012} 4 1", at)) != std::string::npos; at++) bossFloors++;
	for (size_t at = 0; (at = cave.find("{f007} 4 1", at)) != std::string::npos; at++) geysers++;
	MODS_CHECK_EQ(keys, 10);
	MODS_CHECK_EQ(bossFloors, 10);
	MODS_CHECK_EQ(geysers, 1);
}
