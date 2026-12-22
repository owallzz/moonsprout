// p2mods_selftest: 2-Player Battle arenas added by a mod (port/mods/pure/arenas.*, the validators and
// Scan::arenas), and the arenas that come with Moonsprout. What needs the disc (map units, doors,
// fairness) is checked by tools/mods/check_arenas.py.
#include "test.hpp"

#include "pure/arenas.hpp"
#include "pure/modset.hpp"
#include "pure/validate.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

#if defined(_WIN32)
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

using namespace mppm::mods;
using namespace mppm::mods::pure;
namespace fs = std::filesystem;

namespace {

std::string one(const std::string& fields)
{
	return R"({"arenas":[{"name":"Pit","cave":"pit.txt","layout":"pit_edit.txt")" + fields + "}]}";
}

bool rejects(const std::string& json, const char* text)
{
	const ArenaList l = parse_arenas(json);
	return l.arenas.empty() &&
	       std::any_of(l.errors.begin(), l.errors.end(), [&](const std::string& e) { return e.find(text) != std::string::npos; });
}

std::string bti(int w, int h, size_t bytes)
{
	std::string b(0x20, '\0');
	b[0] = 14;
	b[2] = (char)(w >> 8);
	b[3] = (char)w;
	b[4] = (char)(h >> 8);
	b[5] = (char)h;
	b[0x1F] = 0x20;
	b.append(bytes, '\0');
	return b;
}

std::string picture_problem(const std::string& b) { return check_picture(reinterpret_cast<const uint8_t*>(b.data()), b.size()); }

std::vector<Issue> validate(const std::string& key, const std::string& data)
{
	std::vector<Issue> issues;
	validate_file(key, "files" + key, reinterpret_cast<const uint8_t*>(data.data()), data.size(), issues);
	return issues;
}

struct TempDir {
	fs::path path = fs::temp_directory_path() / ("p2mods_arenas_" + std::to_string((long)getpid()));
	TempDir() { fs::remove_all(path); }
	~TempDir()
	{
		std::error_code ec;
		fs::remove_all(path, ec);
	}
	void write(const std::string& rel, const std::string& text) const
	{
		fs::create_directories((path / rel).parent_path());
		std::ofstream(path / rel, std::ios::binary) << text;
	}
	void mod(const std::string& id, const std::string& arena) const
	{
		write(id + "/mod.json", R"({"id":")" + id + R"(","version":"1.0.0","files":["files/user/mppm/vs/arenas.json"]})");
		write(id + "/files/user/mppm/vs/arenas.json",
		      R"({"arenas":[{"name":")" + arena + R"(","cave":"a.txt","layout":"b.txt"}]})");
	}
};

} // namespace

MODS_TEST(arena_list_values)
{
	ArenaList l = parse_arenas(one(""));
	MODS_CHECK(l.errors.empty() && l.arenas.size() == 1);
	const Arena d = l.arenas.at(0);
	MODS_CHECK(d.name == "Pit" && d.picture.empty() && d.spicy == 2 && d.bitter == 2 && d.marbles == 7 && d.seconds == 0);
	MODS_CHECK_EQ(arena_cave_path(d), std::string("/user/Mukki/mapunits/caveinfo/pit.txt"));
	MODS_CHECK_EQ(arena_layout_path(d), std::string("/user/Abe/vs/pit_edit.txt"));
	MODS_CHECK_EQ(arena_picture_path(d), std::string());

	MODS_CHECK_EQ(parse_arenas(one(R"(,"seconds":3600)")).arenas.at(0).seconds, 3600);
	l = parse_arenas(one(R"(,"picture":"pit.bti","spicy":0,"bitter":9,"marbles":1,"seconds":300)"));
	MODS_CHECK(l.errors.empty() && l.arenas.size() == 1);
	const Arena a = l.arenas.at(0);
	MODS_CHECK(a.spicy == 0 && a.bitter == 9 && a.marbles == 1 && a.seconds == 300);
	MODS_CHECK_EQ(arena_picture_path(a), std::string("/user/mppm/vs/pit.bti"));
}

MODS_TEST(arena_list_rejects)
{
	MODS_CHECK(rejects("", "not a JSON object"));
	MODS_CHECK(rejects("[]", "not a JSON object"));
	MODS_CHECK(rejects(std::string(5000, '['), "not a JSON object"));
	MODS_CHECK(rejects("{}", "at least 1 arena"));
	MODS_CHECK(rejects(R"({"arenas":[]})", "at least 1 arena"));
	MODS_CHECK(rejects(std::string(kMaxArenaListSize + 1, ' '), "larger than 64 KiB"));
	std::string many;
	for (size_t i = 0; i <= kMaxArenas; i++) many += (i ? "," : "") + std::string("{}");
	MODS_CHECK(rejects(R"({"arenas":[)" + many + "]}", "at most 16"));
	MODS_CHECK(rejects(R"({"arenas":[3]})", "Arena 1: not a JSON object"));
	MODS_CHECK(rejects(R"({"arenas":[{"name":"Pit","layout":"b.txt"}]})", "\"cave\" is missing"));

	// The title font has no digits; the names must be told apart.
	for (const char* name : {"", " Pit", "Pit 2", "Caf\xC3\xA9", "A name that is much too long"}) {
		MODS_CHECK(rejects(R"({"arenas":[{"name":")" + std::string(name) + R"(","cave":"a.txt","layout":"b.txt"}]})", "\"name\" must be"));
	}
	const std::string pit = R"({"name":"Pit","cave":"a.txt","layout":"b.txt"})", pit2 = R"({"name":"pit","cave":"a.txt","layout":"b.txt"})";
	MODS_CHECK(rejects("{\"arenas\":[" + pit + "," + pit2 + "]}", "Arena 2: another arena has the same name"));

	// File names stay in their folder and fit the game's 64 bytes.
	for (const std::string& file : {std::string("../a.txt"), std::string("a/b.txt"), std::string("a b"), std::string(61, 'a')}) {
		MODS_CHECK(rejects(R"({"arenas":[{"name":"Pit","cave":")" + file + R"(","layout":"b.txt"}]})", "must be a file name"));
	}
	// Only .bti files are checked before the game draws them.
	MODS_CHECK(rejects(one(R"(,"picture":"pit.txt")"), "must be a .bti file"));
	MODS_CHECK(parse_arenas(one(R"(,"picture":"Pit.BTI")")).errors.empty());
	for (const char* bad : {R"("marbles":0)", R"("marbles":8)", R"("spicy":-1)", R"("bitter":100)", R"("seconds":1.5)", R"("seconds":"9")",
	                        R"("seconds":3601)", R"("seconds":18446744073709551615)"}) {
		MODS_CHECK(rejects(one(std::string(",") + bad), "must be a whole number"));
	}
}

MODS_TEST(arena_pictures)
{
	MODS_CHECK_EQ(picture_problem(bti(336, 240, 336 * 240 / 2)), std::string());
	MODS_CHECK(!picture_problem("").empty());
	MODS_CHECK(!picture_problem(bti(336, 240, 336 * 240 / 2 - 1)).empty());
	MODS_CHECK(!picture_problem(bti(0, 240, 0)).empty());
	MODS_CHECK(!picture_problem(bti(334, 240, 1 << 20)).empty());
	MODS_CHECK(!picture_problem(bti(2048, 8, 1 << 20)).empty());
	std::string other = bti(8, 8, 32);
	other[0]          = 6;
	MODS_CHECK(!picture_problem(other).empty());
	std::string far = bti(8, 8, 32);
	far[0x1C]       = 1; // the image would start outside the file
	MODS_CHECK(!picture_problem(far).empty());
}

MODS_TEST(arena_validators)
{
	MODS_CHECK(validate(kArenaListKey, one("")).empty());
	MODS_CHECK(validate(kArenaListKey, "{}").size() == 1 && validate(kArenaListKey, "{}")[0].severity == Severity::Error);
	MODS_CHECK(validate("/user/mppm/vs/pit.bti", bti(8, 8, 32)).empty());
	MODS_CHECK(validate("/user/mppm/vs/pit.bti", "hello").size() == 1);
	MODS_CHECK(validate("/user/other/pit.bti", "hello").empty()); // only the stage pictures
}

MODS_TEST(arena_names_of_a_scan)
{
	TempDir t;
	t.mod("first", "Pit");
	t.mod("second", "Hill");
	const auto names = [&](const std::string& order, bool namesOnly) {
		t.write("load_order.txt", order);
		ScanOptions o;
		o.readAll   = !namesOnly;
		o.namesOnly = namesOnly;
		return scan_dir(t.path, "0.1.0", o).scan.arenas;
	};
	using Names = std::vector<std::string>;
	for (const bool quick : {false, true}) {
		MODS_CHECK(names("-first\n-second\n", quick) == Names{});
		MODS_CHECK(names("first\n-second\n", quick) == Names{"Pit"});
		MODS_CHECK(names("first\nsecond\n", quick) == Names{"Hill"}); // the last list is used, as for any file
		MODS_CHECK(names("second\nfirst\n", quick) == Names{"Pit"});
	}
}

MODS_TEST(arena_mod_that_ships)
{
	const fs::path mod = fs::path(MPPM_BUNDLED_MODS_DIR) / "battle-arenas";
	std::string text;
	MODS_CHECK(read_file(mod / "files/user/mppm/vs/arenas.json", kMaxArenaListSize, &text));
	const ArenaList l = parse_arenas(text);
	MODS_CHECK(l.errors.empty());
	MODS_CHECK_EQ(l.arenas.size(), (size_t)6);

	TempDir t;
	fs::create_directories(t.path);
	fs::copy(mod, t.path / "battle-arenas", fs::copy_options::recursive);
	t.write("load_order.txt", "battle-arenas\n");
	const FullScan full = scan_dir(t.path, "0.1.0", ScanOptions{});
	MODS_CHECK_EQ(full.scan.enabledValid, 1);
	MODS_CHECK(full.scan.mods.at(0).issues.empty());
	MODS_CHECK_EQ(full.scan.arenas.size(), l.arenas.size());
	// Every file an arena names comes with the mod, and the disc's own stage list is left alone.
	const std::vector<std::string>& keys = full.scan.mods.at(0).keys;
	const auto has = [&](std::string path) {
		std::transform(path.begin(), path.end(), path.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; });
		return std::binary_search(keys.begin(), keys.end(), path);
	};
	for (const Arena& a : l.arenas) {
		MODS_CHECK(has(arena_cave_path(a)) && has(arena_layout_path(a)) && has(arena_picture_path(a)));
	}
	MODS_CHECK_EQ(keys.size(), l.arenas.size() * 3 + 1);
	MODS_CHECK(!has("/user/Abe/vs/stages.txt"));
}
