// Challenge Mode courses from mods (p2_course.h): finds the mounted mods' course files, puts them
// into the player's own Challenge list and serves the result next to the mods' files.
#include "p2_course.h"

#include "p2_mods.h"
#include "p2_mods.hpp"

#include "overlay.hpp"
#include "pure/course.hpp"

#include <dolphin/dvd.h>

#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace pure = mppm::mods::pure;

constexpr uint32_t kMaxFile        = 1u << 20; // small text files
constexpr uint32_t kFirstNameId    = 4900;     // the message of the course name with 2d index 0
constexpr uint32_t kNoCode         = 0xFFFFFFFFu;

// Plain arrays: the functions the game calls must not allocate (the game's operator new uses its
// own heaps).
struct Replaced {
	bool on         = false;
	int floors      = 0;
	uint32_t nameId = 0;
	uint32_t code   = kNoCode;
	char name[40]   = {0};
	char text[104]  = {0}; // the stock name's leading tags, then the name
};
Replaced sCourses[pure::kCourseSlots];
bool sAny = false;

std::optional<std::string> read_text(const std::string& path)
{
	DVDFileInfo fi{};
	if (!DVDOpen(path.c_str(), &fi)) return std::nullopt;
	const uint32_t len = fi.length;
	std::string text;
	bool ok = len <= kMaxFile;
	if (ok && len > 0) {
		text.resize(len);
		ok = DVDReadPrio(&fi, text.data(), static_cast<s32>(len), 0, 2) >= static_cast<s32>(len);
	}
	DVDClose(&fi);
	if (!ok) return std::nullopt;
	return text;
}

} // namespace

extern "C" void p2_course_apply(void)
{
	if (p2_mods_count() == 0) return; // no course file is on the disc
	std::optional<std::string> list;
	Replaced found[pure::kCourseSlots];
	bool any = false;
	for (int number = 1; number <= pure::kCourseSlots; number++) {
		const std::string key = pure::course_key(number);
		if (DVDConvertPathToEntrynum(key.c_str()) < 0) continue;
		const auto refuse = [&](const std::string& why) {
			std::fprintf(stderr, "mppm: mods: Challenge course %d stays as on the disc: %s\n", number, why.c_str());
		};
		std::string why;
		const auto json   = read_text(key);
		const auto course = json ? pure::parse_course(*json, &why) : std::nullopt;
		if (!course) {
			refuse(json ? why : key + " could not be read");
			continue;
		}
		// The game reads one floor time per floor without a bounds check (GameState::init).
		const auto cave  = read_text(pure::kCourseCaveDir + course->cave);
		const int floors = cave ? pure::cave_floors(*cave) : 0;
		if (floors != static_cast<int>(course->floorSeconds.size())) {
			refuse(cave ? course->cave + " has " + std::to_string(floors) + " floors, \"floor_seconds\" has " +
			                  std::to_string(course->floorSeconds.size())
			            : course->cave + " was not found");
			continue;
		}
		if (!list) list = read_text(pure::kCourseList);
		if (!list) {
			refuse("the Challenge list could not be read");
			return;
		}
		int nameIndex = 0;
		auto changed  = pure::splice_course(*list, number, *course, &nameIndex, &why);
		if (!changed) {
			refuse(why);
			continue;
		}
		list        = std::move(changed);
		any         = true;
		Replaced& r = found[number - 1];
		r.on        = true;
		r.floors    = floors;
		r.nameId    = kFirstNameId + static_cast<uint32_t>(nameIndex);
		std::snprintf(r.name, sizeof(r.name), "%s", course->name.c_str());
		std::fprintf(stderr, "mppm: mods: Challenge course %d is \"%s\" (%s, %d floors)\n", number, r.name,
		             course->cave.c_str(), floors);
	}
	if (!any) return;

	auto* blob = new mppm::mods::overlay::Blob; // lives for the process, like the mods' blobs
	uint8_t* p = mppm::mods::overlay::alloc_blob(list->size(), blob);
	if (p == nullptr) {
		delete blob;
		std::fprintf(stderr, "mppm: mods: no Challenge course was changed: out of memory\n");
		return;
	}
	std::memcpy(p, list->data(), list->size());
	std::vector<std::string> failed;
	if (!mppm::mods::register_extra_files({{pure::kCourseList, blob}}, &failed)) {
		mppm::mods::overlay::free_blob(blob);
		std::fprintf(stderr, "mppm: mods: no Challenge course was changed: the list could not be served\n");
		return;
	}
	for (int i = 0; i < pure::kCourseSlots; i++) sCourses[i] = found[i];
	sAny = true;
}

extern "C" int p2_course_replaced(int index)
{
	return sAny && index >= 0 && index < pure::kCourseSlots && sCourses[index].on ? 1 : 0;
}

extern "C" const char* p2_course_music(int index, int floor, int floorType)
{
	if (!p2_course_replaced(index)) return nullptr;
	// [FloorAlphaType][depth]: soil, metal, concrete, tile, garden, toy.
	static const char* const kMusic[][3] = {
		{"cavesoil_00_0.cnd", "cavesoil_05_0.cnd", "cavesoil_10_3.cnd"},
		{"cavemetal_00_0.cnd", "cavemetal_05_0.cnd", "cavemetal_10_0.cnd"},
		{"caveconc_00_0.cnd", "caveconc_05_0.cnd", "caveconc_10_0.cnd"},
		{"cavetile_00_0.cnd", "cavetile_00_0.cnd", "cavetile_00_0.cnd"},
		{"caveglass_00_0.cnd", "caveglass_00_0.cnd", "caveglass_00_0.cnd"},
		{"cavetsumiki_00_0.cnd", "cavetsumiki_00_0.cnd", "cavetsumiki_00_0.cnd"},
	};
	constexpr int kTypes = static_cast<int>(sizeof(kMusic) / sizeof(kMusic[0]));
	if (floorType < 0 || floorType >= kTypes) floorType = 0;
	const int floors = sCourses[index].floors;
	int depth        = floors > 0 ? floor * 3 / floors : 0;
	if (depth < 0) depth = 0;
	if (depth > 2) depth = 2;
	return kMusic[floorType][depth];
}

extern "C" void p2_course_message_id(uint32_t id, uint32_t variant, uint32_t code)
{
	if (!sAny || variant != 0 || code == kNoCode) return;
	for (Replaced& r : sCourses) {
		if (r.on && r.nameId == id) r.code = code;
	}
}

extern "C" const char* p2_course_message_text(uint32_t code, const char* stock)
{
	if (!sAny || stock == nullptr || code == kNoCode) return stock;
	for (Replaced& r : sCourses) {
		if (!r.on || r.code != code) continue;
		if (r.text[0] == '\0') {
			// Format tags are 0x1A, their whole length in bytes, then data that may hold zeros.
			size_t tags = 0;
			while (stock[tags] == 0x1A) {
				const size_t len = static_cast<uint8_t>(stock[tags + 1]);
				if (len < 2 || tags + len + sizeof(r.name) > sizeof(r.text)) break;
				tags += len;
			}
			std::memcpy(r.text, stock, tags);
			std::memcpy(r.text + tags, r.name, std::strlen(r.name) + 1);
		}
		return r.text;
	}
	return stock;
}
