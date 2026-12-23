// 2-Player Battle arenas added by a mod: see arenas.hpp.
#include "arenas.hpp"

#include "paths.hpp"

#include <nlohmann/json.hpp>

#include <set>

namespace mppm::mods::pure {

namespace {

constexpr size_t kMaxNameChars = 24;
constexpr size_t kMaxFileChars = 60; // the game keeps 64 bytes with the final NUL
constexpr size_t kBtiHeader    = 0x20;

bool name_ok(const std::string& s)
{
	if (s.empty() || s.size() > kMaxNameChars || s.front() == ' ' || s.back() == ' ') return false;
	for (const char c : s) {
		const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
		if (!letter && std::string_view(" '&!?-").find(c) == std::string_view::npos) return false;
	}
	return true;
}

bool file_ok(const std::string& s)
{
	if (s.empty() || s.size() > kMaxFileChars || s.front() == '.' || s.back() == '.') return false;
	for (const char c : s) {
		const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
		                c == '_' || c == '-';
		if (!ok) return false;
	}
	return true;
}

unsigned be16(const uint8_t* p) { return (unsigned)p[0] << 8 | p[1]; }
uint32_t be32(const uint8_t* p) { return (uint32_t)be16(p) << 16 | be16(p + 2); }

} // namespace

ArenaList parse_arenas(std::string_view text)
{
	ArenaList out;
	const auto fail = [&](std::string message) { out.errors.push_back(std::move(message)); };
	if (text.size() > kMaxArenaListSize) {
		fail("The arena list is larger than 64 KiB.");
		return out;
	}
	// The depth limit keeps a hostile file from using up the stack.
	bool deep = false;
	const nlohmann::json root = nlohmann::json::parse(
	    text.begin(), text.end(),
	    [&](int depth, nlohmann::json::parse_event_t, nlohmann::json&) {
		    if (depth > 8) deep = true;
		    return !deep;
	    },
	    false);
	if (deep || root.is_discarded() || !root.is_object()) {
		fail("The arena list is not a JSON object.");
		return out;
	}
	const auto list = root.find("arenas");
	if (list == root.end() || !list->is_array() || list->empty()) {
		fail("The arena list needs \"arenas\", a list with at least 1 arena.");
		return out;
	}
	if (list->size() > kMaxArenas) {
		fail("The arena list has " + std::to_string(list->size()) + " arenas; at most " + std::to_string(kMaxArenas) +
		     " can be added.");
		return out;
	}
	std::set<std::string> names;
	for (size_t i = 0; i < list->size(); i++) {
		const nlohmann::json& j = (*list)[i];
		const std::string where = "Arena " + std::to_string(i + 1) + ": ";
		if (!j.is_object()) {
			fail(where + "not a JSON object.");
			continue;
		}
		Arena a;
		const auto string = [&](const char* key, bool required, std::string* to) {
			const auto it = j.find(key);
			if (it == j.end()) {
				if (required) fail(where + "\"" + key + "\" is missing.");
				return false;
			}
			if (!it->is_string()) {
				fail(where + "\"" + key + "\" must be a string.");
				return false;
			}
			*to = it->get<std::string>();
			return true;
		};
		const auto number = [&](const char* key, int low, int high, int* to) {
			const auto it = j.find(key);
			if (it == j.end()) return;
			// A value past int64 arrives as unsigned or float, so compare as double.
			if (!it->is_number_integer() || it->get<double>() < low || it->get<double>() > high) {
				fail(where + "\"" + key + "\" must be a whole number from " + std::to_string(low) + " to " +
				     std::to_string(high) + ".");
				return;
			}
			*to = it->get<int>();
		};
		if (string("name", true, &a.name)) {
			if (!name_ok(a.name)) {
				fail(where + "\"name\" must be 1 to 24 characters: letters, spaces and ' & ! ? - (the title font has no others).");
			} else if (!names.insert(ascii_lower(a.name)).second) {
				fail(where + "another arena has the same name.");
			}
		}
		const auto file = [&](const char* key, bool required, std::string* to) {
			if (string(key, required, to) && !file_ok(*to)) {
				fail(where + "\"" + key + "\" must be a file name of at most 60 characters.");
			}
		};
		file("cave", true, &a.cave);
		file("layout", true, &a.layout);
		file("picture", false, &a.picture);
		// check_picture looks at the .bti files only, and the game draws whatever file is named here.
		if (!a.picture.empty() && !ascii_lower(a.picture).ends_with(".bti")) fail(where + "\"picture\" must be a .bti file.");
		number("spicy", 0, 99, &a.spicy);
		number("bitter", 0, 99, &a.bitter);
		number("marbles", 1, 7, &a.marbles);
		number("seconds", 0, 3600, &a.seconds);
		out.arenas.push_back(std::move(a));
	}
	if (!out.errors.empty()) out.arenas.clear();
	return out;
}

std::string arena_cave_path(const Arena& a) { return "/user/Mukki/mapunits/caveinfo/" + a.cave; }
std::string arena_layout_path(const Arena& a) { return "/user/Abe/vs/" + a.layout; }
std::string arena_picture_path(const Arena& a) { return a.picture.empty() ? std::string() : "/user/mppm/vs/" + a.picture; }

std::string check_picture(const uint8_t* data, size_t size)
{
	if (size < kBtiHeader) return "The picture is not a .bti texture.";
	const unsigned format = data[0], w = be16(data + 2), h = be16(data + 4), palette = be16(data + 0x0A);
	const uint32_t offset = be32(data + 0x1C);
	if (format != 14 || palette != 0 || data[0x10] != 0 || offset != kBtiHeader) {
		return "The picture must be a .bti texture in CMPR format without mipmaps.";
	}
	if (w == 0 || h == 0 || w > 1024 || h > 1024 || w % 8 != 0 || h % 8 != 0) {
		return "The picture's width and height must be multiples of 8, at most 1024.";
	}
	if (size < kBtiHeader + (size_t)w * h / 2) return "The picture file is too short for its size.";
	return "";
}

} // namespace mppm::mods::pure
