// Challenge Mode courses from mods: see course.hpp.
#include "course.hpp"

#include "manifest.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace mppm::mods::pure {

namespace {

constexpr std::string_view kKeyPrefix = "/user/mppm/challenge/course_";
constexpr std::string_view kKeySuffix = ".json";
constexpr size_t kMaxBytes            = 64 * 1024;
constexpr size_t kMaxName             = 32;
constexpr double kMaxFloorSeconds     = 9999.0;
constexpr int kMaxPikmin              = 100; // TChallengeSelect::setInfo asserts it, and it is the field limit
constexpr int kMaxSprays              = 99;

// The color names in PikiContainer order. The seventh (carrot) is never on a course.
constexpr std::pair<const char*, int> kColors[] = {{"blue", 0},   {"red", 1},   {"yellow", 2},
	                                               {"purple", 3}, {"white", 4}, {"bulbmin", 5}};

struct Token {
	size_t begin = 0;
	size_t end   = 0;
};

bool separator(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// The next token as Stream's text mode reads it, with { and } as tokens of their own. False at the end.
bool next_token(std::string_view s, size_t* pos, Token* out)
{
	size_t i = *pos;
	while (i < s.size() && s[i] != '\0') {
		if (separator(s[i])) {
			i++;
		} else if (s[i] == '#') {
			while (i < s.size() && s[i] != '\n' && s[i] != '\0') i++;
		} else {
			break;
		}
	}
	if (i >= s.size() || s[i] == '\0') return false;
	out->begin = i;
	if (s[i] == '{' || s[i] == '}') {
		i++;
	} else {
		while (i < s.size() && !separator(s[i]) && s[i] != '{' && s[i] != '}' && s[i] != '#' && s[i] != '\0') i++;
	}
	out->end = i;
	*pos     = i;
	return true;
}

bool whole_number(std::string_view s, int* out)
{
	if (s.empty() || s.size() > 6) return false;
	int n = 0;
	for (const char c : s) {
		if (c < '0' || c > '9') return false;
		n = n * 10 + (c - '0');
	}
	*out = n;
	return true;
}

// A whole JSON number in lo..hi.
bool json_int(const nlohmann::json& v, int lo, int hi, int* out)
{
	if (v.is_number_unsigned()) {
		const auto n = v.get<uint64_t>();
		if (n > static_cast<uint64_t>(hi) || (lo > 0 && n < static_cast<uint64_t>(lo))) return false;
		*out = static_cast<int>(n);
		return true;
	}
	return false;
}

bool cave_name_ok(std::string_view s)
{
	// StageData::mCaveInfoFilename holds 64 bytes.
	if (s.size() < 5 || s.size() > 63 || s.front() == '.' || s.substr(s.size() - 4) != ".txt") return false;
	for (const char c : s) {
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
			return false;
		}
	}
	return true;
}

} // namespace

std::string course_key(int number)
{
	char buf[64];
	std::snprintf(buf, sizeof(buf), "%.*s%02d%.*s", static_cast<int>(kKeyPrefix.size()), kKeyPrefix.data(), number,
	              static_cast<int>(kKeySuffix.size()), kKeySuffix.data());
	return buf;
}

int course_number(std::string_view key)
{
	if (key.size() < kKeyPrefix.size() + kKeySuffix.size() || key.substr(0, kKeyPrefix.size()) != kKeyPrefix ||
	    key.substr(key.size() - kKeySuffix.size()) != kKeySuffix) {
		return -1;
	}
	const std::string_view digits = key.substr(kKeyPrefix.size(), key.size() - kKeyPrefix.size() - kKeySuffix.size());
	int n = 0;
	if (digits.size() != 2 || !whole_number(digits, &n) || n < 1 || n > kCourseSlots) return 0;
	return n;
}

std::optional<Course> parse_course(std::string_view text, std::string* error)
{
	const auto fail = [error](std::string message) -> std::optional<Course> {
		if (error) *error = std::move(message);
		return std::nullopt;
	};
	if (text.size() > kMaxBytes) return fail("The course file is larger than 64 KiB.");
	if (json_depth(text) > kManifestMaxDepth) return fail("The course file is nested too deeply.");
	const nlohmann::json root = nlohmann::json::parse(text.begin(), text.end(), nullptr, false);
	if (!root.is_object()) return fail("The course file is not a JSON object.");
	for (const auto& [key, value] : root.items()) {
		if (key != "name" && key != "cave" && key != "pikmin" && key != "bitter_sprays" && key != "spicy_sprays" &&
		    key != "floor_seconds") {
			return fail("The course file has an unknown key \"" + key.substr(0, 32) + "\".");
		}
	}

	Course c;
	const auto name = root.find("name");
	if (name == root.end() || !name->is_string()) return fail("The course needs a \"name\".");
	c.name = name->get<std::string>();
	bool printable = !c.name.empty() && c.name.size() <= kMaxName;
	for (const char ch : c.name) printable = printable && ch >= ' ' && ch <= '~'; // what the game's font has
	if (!printable) return fail("The course \"name\" must be 1 to 32 plain ASCII characters.");

	const auto cave = root.find("cave");
	if (cave == root.end() || !cave->is_string() || !cave_name_ok(cave->get_ref<const std::string&>())) {
		return fail("The course needs a \"cave\": the name of a .txt file in user/Mukki/mapunits/caveinfo.");
	}
	c.cave = cave->get<std::string>();

	const auto pikmin = root.find("pikmin");
	if (pikmin == root.end() || !pikmin->is_object()) return fail("The course needs \"pikmin\".");
	int total = 0;
	for (const auto& [key, value] : pikmin->items()) {
		int color = -1;
		for (const auto& [colorName, index] : kColors) {
			if (key == colorName) color = index;
		}
		if (color < 0) return fail("\"pikmin\" has an unknown color \"" + key.substr(0, 32) + "\".");
		if (!value.is_array() || value.size() != 3) {
			return fail("\"pikmin\": \"" + key + "\" must be three numbers: leaf, bud and flower.");
		}
		for (size_t i = 0; i < 3; i++) {
			if (!json_int(value[i], 0, kMaxPikmin, &c.pikmin[color][i])) {
				return fail("\"pikmin\": \"" + key + "\" must be three whole numbers from 0 to 100.");
			}
			total += c.pikmin[color][i];
		}
	}
	if (total < 1 || total > kMaxPikmin) return fail("A course starts with 1 to 100 Pikmin in all.");

	for (const auto& [key, out] : {std::pair<const char*, int*>{"bitter_sprays", &c.bitterSprays},
	                               std::pair<const char*, int*>{"spicy_sprays", &c.spicySprays}}) {
		const auto it = root.find(key);
		if (it != root.end() && !json_int(*it, 0, kMaxSprays, out)) {
			return fail(std::string("\"") + key + "\" must be a whole number from 0 to 99.");
		}
	}

	const auto floors = root.find("floor_seconds");
	if (floors == root.end() || !floors->is_array() || floors->empty() ||
	    floors->size() > static_cast<size_t>(kCourseMaxFloors)) {
		return fail("The course needs \"floor_seconds\": one number per floor, 1 to 100 floors.");
	}
	for (const auto& v : *floors) {
		const double s = v.is_number() ? v.get<double>() : 0.0;
		if (!(s >= 1.0 && s <= kMaxFloorSeconds)) return fail("\"floor_seconds\" must be numbers from 1 to 9999.");
		c.floorSeconds.push_back(s);
	}
	return c;
}

std::optional<std::string> splice_course(std::string_view list, int number, const Course& course, int* nameIndex,
                                         std::string* error)
{
	const auto fail = [error](const char* message) -> std::optional<std::string> {
		if (error) *error = message;
		return std::nullopt;
	};
	size_t pos = 0;
	Token tok;
	if (!next_token(list, &pos, &tok)) return fail("the Challenge list is empty"); // the number of courses

	// The block's place in the text and its values (StageData::read, vsStageData.cpp).
	size_t open = 0, close = 0;
	std::vector<std::string_view> values;
	int block = 0, depth = 0;
	while (close == 0 && next_token(list, &pos, &tok)) {
		const std::string_view t = list.substr(tok.begin, tok.end - tok.begin);
		if (t == "{") {
			if (depth++ == 0 && ++block == number) open = tok.end;
		} else if (t == "}") {
			if (--depth < 0) return fail("the Challenge list's braces do not balance");
			if (depth == 0 && block == number) close = tok.begin;
		} else if (block == number && depth > 0) {
			values.push_back(t);
		}
	}
	if (close == 0) return fail("the Challenge list has no such course");
	// version, cave, 7 x 3 Pikmin, time, bitter, spicy, floors, treasures, 2d index
	constexpr size_t kIndexAt = 2 + 21 + 5;
	int version = 0, index = 0;
	if (values.size() <= kIndexAt || !whole_number(values[0], &version) || version < 3 ||
	    !whole_number(values[kIndexAt], &index) || index >= kCourseSlots) {
		return fail("the Challenge list's course could not be read");
	}

	std::string body = "\r\n\t4 \t# version\r\n\t" + course.cave + " \r\n";
	const auto line = [&body](const std::string& value, const char* what) {
		body += "\t" + value + " \t# " + what + "\r\n";
	};
	const auto seconds = [](double s) {
		char buf[32];
		std::snprintf(buf, sizeof(buf), "%d.%03d", static_cast<int>(s), static_cast<int>((s - static_cast<int>(s)) * 1000.0));
		return std::string(buf); // never a locale's decimal comma
	};
	for (const auto& color : course.pikmin) {
		for (const int n : color) line(std::to_string(n), "pikmin");
	}
	line("0.000", "time");
	line(std::to_string(course.bitterSprays), "bitter sprays");
	line(std::to_string(course.spicySprays), "spicy sprays");
	line(std::to_string(course.floorSeconds.size()), "floors");
	line("0", "treasures");
	line(std::to_string(index), "2d index");
	for (const double s : course.floorSeconds) line(seconds(s), "floor time");

	if (nameIndex) *nameIndex = index;
	std::string out(list.substr(0, open));
	out += body;
	out += list.substr(close);
	return out;
}

int cave_floors(std::string_view caveinfo)
{
	// CaveInfo::read starts with its Parms: {c000} size value ... {_eof}. The braces are separators.
	size_t pos = 0;
	Token tok;
	std::string_view last[3]; // the id, size and value being read
	size_t have = 0;
	while (next_token(caveinfo, &pos, &tok)) {
		const std::string_view t = caveinfo.substr(tok.begin, tok.end - tok.begin);
		if (t == "{" || t == "}") continue;
		if (have == 0 && t == "_eof") return 0;
		last[have++] = t;
		if (have < 3) continue;
		have  = 0;
		int n = 0;
		if (last[0] == "c000") return whole_number(last[2], &n) ? n : 0;
	}
	return 0;
}

} // namespace mppm::mods::pure
