#include "gamedata.hpp"

#include "caveinfo.hpp"

#include "../../mods/pure/archive_index.hpp"

#include <cctype>

namespace mppm::rando {

namespace {

constexpr int kMaxCount = 4096;

// Reads tokens in order; fails once at the end.
class Tokens {
public:
	explicit Tokens(const std::string& text) : mDoc(text) { }
	bool ok() const { return mOk; }
	bool done() const { return mPos >= mDoc.size(); }
	std::string next()
	{
		if (mPos >= mDoc.size()) {
			mOk = false;
			return {};
		}
		return mDoc.token(mPos++);
	}
	int integer() { return to_int(next()); }
	int count()
	{
		const int n = integer();
		if (n < 0 || n > kMaxCount) {
			mOk = false;
			return 0;
		}
		return n;
	}

private:
	TextDoc mDoc;
	size_t mPos = 0;
	bool mOk    = true;
};

std::string lower(std::string s)
{
	for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

uint32_t be32(const uint8_t* p)
{
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

} // namespace

std::optional<std::vector<Course>> parse_stages(const std::string& text, std::string* error)
{
	Tokens t(text);
	const int courseCount = t.count();
	std::vector<Course> out;
	for (int c = 0; c < courseCount && t.ok(); c++) {
		Course course;
		// Key/value lines up to "end" (name, folder, ..., start x y z, startangle a, end).
		for (int guard = 0;; guard++) {
			const std::string key = t.next();
			if (!t.ok() || guard > 64) {
				if (error) *error = "a course has no end";
				return std::nullopt;
			}
			if (key == "end") break;
			if (key == "name") course.name = t.next();
		}
		for (int list = 0; list < 2 && t.ok(); list++) { // LimitGenInfo, nonloop and loop: file from to max
			const int n = t.count();
			for (int i = 0; i < n * 4 && t.ok(); i++) t.next();
		}
		const int caves = t.count();
		for (int i = 0; i < caves && t.ok(); i++) {
			StageCave cave;
			cave.course    = c;
			cave.index     = i;
			cave.id        = t.next();
			cave.treasures = t.integer();
			cave.file      = t.next();
			course.caves.push_back(cave);
		}
		t.integer(); // ground treasure count
		out.push_back(std::move(course));
	}
	if (!t.ok()) {
		if (error) *error = "stages.txt ends early";
		return std::nullopt;
	}
	return out;
}

std::vector<StageCave> story_caves(const std::vector<Course>& courses)
{
	std::vector<StageCave> out;
	for (size_t c = 0; c < courses.size() && c < 4; c++) {
		for (const StageCave& cave : courses[c].caves) {
			if (cave.id == "test" || lower(cave.file) == "caveinfo.txt" || cave.file.find('.') == std::string::npos) {
				continue;
			}
			out.push_back(cave);
		}
	}
	return out;
}

std::optional<std::vector<UnitRef>> parse_unit_list(const std::string& text, std::string* error)
{
	Tokens t(text);
	const int n = t.count();
	std::vector<UnitRef> out;
	for (int u = 0; u < n && t.ok(); u++) {
		UnitRef ref;
		t.next(); // version
		ref.folder = t.next();
		t.next(); // dX
		t.next(); // dZ
		ref.roomType = t.integer();
		t.next(); // room flags (two)
		t.next();
		const int doors = t.count();
		for (int d = 0; d < doors && t.ok(); d++) {
			for (int k = 0; k < 4; k++) t.next(); // index, dir, offs, wpindex
			const int links = t.count();
			for (int l = 0; l < links * 3 && t.ok(); l++) t.next(); // dist, door id, teki flag
		}
		out.push_back(std::move(ref));
	}
	if (!t.ok()) {
		if (error) *error = "the unit list ends early";
		return std::nullopt;
	}
	return out;
}

std::optional<uint32_t> parse_layout_spawns(const std::string& text)
{
	Tokens t(text);
	const int n = t.count();
	uint32_t mask = 0;
	for (int i = 0; i < n && t.ok(); i++) {
		const int type = t.integer();
		for (int k = 0; k < 7; k++) t.next(); // x y z, angle, radius, min, max
		if (type >= 0 && type < 32) mask |= 1u << type;
	}
	if (!t.ok()) return std::nullopt;
	return mask;
}

int parse_waterbox_count(const std::string& text)
{
	Tokens t(text);
	if (t.done()) return 0;
	t.next(); // type
	const int n = t.count();
	return t.ok() ? n : 0;
}

UnitSetInfo unit_set_info(const std::string& unitList,
                          const std::function<std::optional<std::vector<uint8_t>>(const std::string&)>& readTexts)
{
	UnitSetInfo info;
	auto units = parse_unit_list(unitList);
	if (!units || units->empty()) return info;
	for (const UnitRef& u : *units) {
		auto bytes = readTexts(u.folder);
		if (!bytes) return UnitSetInfo{};
		// Rooms have a layout.txt; caps and corridors have none (nothing spawns from a list there).
		if (auto layout = archive_file(*bytes, "layout.txt")) {
			auto spawns = parse_layout_spawns(*layout);
			if (!spawns) return UnitSetInfo{};
			info.spawns |= *spawns;
		}
		if (u.roomType == 0) info.caps = true;
		// "item_cap_*" alcoves hold a treasure (RandItemUnit places items there as well as on type 2).
		if (lower(u.folder).rfind("item_cap", 0) == 0) info.spawns |= 1u << 2;
		if (auto water = archive_file(*bytes, "waterbox.txt"); water && parse_waterbox_count(*water) > 0) info.water = true;
	}
	info.known = true;
	return info;
}

std::optional<std::string> archive_file(const std::vector<uint8_t>& archive, const std::string& name)
{
	namespace ai = mppm::mods::archive_index;
	std::vector<uint8_t> decoded;
	const std::vector<uint8_t>* arc = &archive;
	if (ai::is_yaz0(archive.data(), archive.size())) {
		if (!ai::yaz0_decode(archive.data(), archive.size(), decoded)) return std::nullopt;
		arc = &decoded;
	}
	const uint8_t* b = arc->data();
	const size_t n   = arc->size();
	if (n < 0x40 || be32(b) != 0x52415243 /* RARC */) return std::nullopt;
	const uint64_t dataOff  = uint64_t(be32(b + 0x0c)) + 0x20;
	const uint64_t entries  = be32(b + 0x28);
	const uint64_t entryOff = uint64_t(be32(b + 0x2c)) + 0x20;
	const uint64_t strOff   = uint64_t(be32(b + 0x34)) + 0x20;
	const uint64_t strLen   = be32(b + 0x30);
	if (entries > ai::kMaxFileEntries || entryOff + entries * 0x14 > n || strOff + strLen > n || dataOff > n) {
		return std::nullopt;
	}
	const std::string want = lower(name);
	for (uint64_t i = 0; i < entries; i++) {
		const uint8_t* e = b + entryOff + i * 0x14;
		const uint16_t type = be16(e + 4);
		if (type & 0x0200) continue; // folder
		const uint64_t nameOff = strOff + be16(e + 6);
		if (nameOff >= strOff + strLen) continue;
		uint64_t k = nameOff;
		while (k < strOff + strLen && b[k] != 0) k++;
		if (lower(std::string(reinterpret_cast<const char*>(b + nameOff), k - nameOff)) != want) continue;
		const uint64_t off = dataOff + be32(e + 8);
		const uint64_t sz  = be32(e + 12);
		if (off + sz > n) return std::nullopt;
		return std::string(reinterpret_cast<const char*>(b + off), sz);
	}
	return std::nullopt;
}

} // namespace mppm::rando
