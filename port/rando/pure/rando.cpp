#include "rando.hpp"

#include "prng.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <set>

namespace mppm::rando {

const char* const kLayoutParams[7] = {"f008", "f009", "f00A", "f005", "f006", "f011", "f013"};

namespace {

// PRNG streams (Rng's second argument): one per option.
constexpr uint64_t kStreamTreasures = 1;
constexpr uint64_t kStreamLayouts   = 2;

constexpr uint32_t bit(int n) { return 1u << n; }
constexpr uint32_t kSpawnTreasure = bit(2);
constexpr uint32_t kSpawnHole     = bit(4);
constexpr uint32_t kSpawnStart    = bit(7);

// Treasures that never move. The Spherical Atlas opens the Awakening Wood (OlimarData::getItem), so
// it stays in the Valley of Repose's first cave, where the story expects it.
const char* const kFixedItems[] = {"map01"};

int guaranteed(int weight) { return weight / 10; }

// Whether a TekiInfo/CapInfo name carries a treasure, read as TekiInfo::read does: an optional "$"
// or "$<digit>" (falls from the sky), then the enemy name, and after the first "_" whose prefix is
// an enemy name, the treasure.
bool falls(const std::string& name) { return !name.empty() && name[0] == '$'; }

} // namespace

bool carries_treasure(std::string name, const std::set<std::string>& enemies)
{
	if (falls(name)) name.erase(0, name.size() > 1 && name[1] >= '1' && name[1] <= '9' ? 2 : 1);
	for (size_t i = 0; i < name.size(); i++) {
		if (name[i] != '_') continue;
		if (enemies.empty() || enemies.count(name.substr(0, i)) != 0) return i + 1 < name.size();
	}
	return false;
}

namespace {

// Alcoves a CapInfo entry fills: two type-0 enemies share one (RandCapEnemyUnit).
int alcoves(const TekiEntry& t)
{
	const int n = guaranteed(t.weight);
	return t.type == 0 ? (n + 1) / 2 : n;
}

// Whether an ItemInfo entry takes part in the treasure shuffle: a plain treasure (one guaranteed,
// no random copies) on an entry that is one sublevel (f000 == f001; a range would repeat it on
// every sublevel), and not a fixed one.
bool movable_item(const CaveInfo& cave, size_t floor, size_t i)
{
	if (cave.get_int(floor, "f000") != cave.get_int(floor, "f001") || cave.item_weight(floor, i) != 10) return false;
	const std::string name = cave.item_name(floor, i);
	for (const char* fixed : kFixedItems) {
		if (name == fixed) return false;
	}
	return true;
}

struct Treasure {
	std::string name;
	int weight = 0;
	bool operator<(const Treasure& o) const { return name != o.name ? name < o.name : weight < o.weight; }
	bool operator==(const Treasure&) const = default;
};

using Bundle = std::vector<std::string>;

// What the randomizer knows about one floor of the original game.
struct FloorData {
	FloorRef ref;
	int course = 0;
	std::string caveId;
	bool eligible = false;      // a normal floor whose layout may move
	uint32_t need  = 0;         // spawn types its content needs (that its own layout offers)
	bool needCaps  = false;
	// The game places guaranteed enemies in list order, so a carried treasure needs a spot for every
	// guaranteed enemy of its spawn type listed up to it (carryNeed); a layout offers at least the spots
	// its own floor filled (carryHave). The same for alcoves, which ground treasures also use.
	std::array<int, 32> carryNeed{};
	std::array<int, 32> carryHave{};
	int items      = 0; // guaranteed ground treasures
	int capNeed    = 0; // alcoves up to the last carrier in CapInfo
	int capHave    = 0; // alcoves the floor's own CapInfo fills (falling ones may share: not counted)
	bool waterOk   = false;     // its cave has water in the original game
	Bundle bundle;              // kLayoutParams values
	const UnitSetInfo* units = nullptr;
};

struct Model {
	std::vector<StageCave> caves;
	std::map<std::string, CaveInfo> vanilla; // file -> parsed original
	std::vector<FloorData> floors;           // in course, cave, floor order
	std::map<FloorRef, size_t> index;        // ref -> floors[]
};

Bundle bundle_of(const CaveInfo& cave, size_t floor)
{
	Bundle b;
	for (const char* id : kLayoutParams) b.push_back(cave.get(floor, id));
	return b;
}

bool has_param(const CaveInfo& cave, size_t floor, const std::string& id)
{
	for (const Param& p : cave.floors[floor].params) {
		if (p.id == id) return true;
	}
	return false;
}

std::optional<Model> build_model(const Input& in, std::string* error)
{
	Model m;
	m.caves = story_caves(in.courses);
	if (m.caves.empty()) {
		if (error) *error = "stages.txt lists no story caves";
		return std::nullopt;
	}
	for (const StageCave& sc : m.caves) {
		if (m.vanilla.count(sc.file)) continue; // the same file listed twice: read once
		auto it = in.caveinfo.find(sc.file);
		if (it == in.caveinfo.end()) {
			if (error) *error = "missing cave file " + sc.file;
			return std::nullopt;
		}
		std::string why;
		auto parsed = parse_caveinfo(it->second, &why);
		if (!parsed) {
			if (error) *error = sc.file + ": " + why;
			return std::nullopt;
		}
		m.vanilla.emplace(sc.file, std::move(*parsed));
	}
	std::set<std::string> seen;
	for (const StageCave& sc : m.caves) {
		if (!seen.insert(sc.file).second) continue;
		const CaveInfo& cave = m.vanilla.at(sc.file);
		bool waterOk = false;
		for (size_t f = 0; f < cave.floors.size(); f++) {
			auto u = in.unitSets.find(cave.get(f, "f008"));
			if (u != in.unitSets.end() && u->second.known && u->second.water) waterOk = true;
		}
		for (size_t f = 0; f < cave.floors.size(); f++) {
			FloorData d;
			d.ref     = {sc.file, f};
			d.course  = sc.course;
			d.caveId  = sc.id;
			d.waterOk = waterOk;
			d.bundle  = bundle_of(cave, f);
			auto u    = in.unitSets.find(cave.get(f, "f008"));
			d.units   = (u != in.unitSets.end() && u->second.known) ? &u->second : nullptr;
			bool allParams = has_param(cave, f, "f012") && has_param(cave, f, "f000") && has_param(cave, f, "f001");
			for (const char* id : kLayoutParams) allParams = allParams && has_param(cave, f, id);
			d.eligible = allParams && d.units != nullptr && cave.get_int(f, "f012") == 0 &&
			             cave.get_int(f, "f000") == cave.get_int(f, "f001");
			std::array<int, 32> upTo{};
			for (const TekiEntry& t : cave.floors[f].teki) {
				if (t.type < 0 || t.type >= 32) continue;
				const size_t ty = static_cast<size_t>(t.type);
				upTo[ty] += guaranteed(t.weight);
				d.carryHave[ty] += guaranteed(t.weight);
				if (t.weight >= 10 && carries_treasure(t.name, in.enemyNames)) d.carryNeed[ty] = upTo[ty];
			}
			for (size_t i = 0; i < cave.floors[f].items.size(); i++) d.items += guaranteed(cave.item_weight(f, i));
			int capUpTo = 0;
			for (const CapEntry& c : cave.floors[f].caps) {
				if (c.empty) continue;
				capUpTo += alcoves(c.teki);
				if (!falls(c.teki.name)) d.capHave += alcoves(c.teki);
				if (c.teki.weight >= 10 && carries_treasure(c.teki.name, in.enemyNames)) d.capNeed = capUpTo;
			}
			if (d.units != nullptr) {
				uint32_t need = kSpawnHole | kSpawnStart;
				for (const TekiEntry& t : cave.floors[f].teki) {
					if (t.weight > 0 && t.type >= 0 && t.type < 32) need |= bit(t.type);
				}
				if (!cave.floors[f].items.empty()) need |= kSpawnTreasure;
				d.need     = need & d.units->spawns;
				d.needCaps = !cave.floors[f].caps.empty() && d.units->caps;
			}
			m.index[d.ref] = m.floors.size();
			m.floors.push_back(std::move(d));
		}
	}
	return m;
}

// Whether floor `to` can take the layout of floor `from`. The game drops what does not fit
// (a spawn point takes so many, alcove enemies go only in "item" alcoves). A plain enemy that does
// not fit only makes the floor easier, but a treasure that does not fit is lost. So a layout only
// takes a floor that asks no more treasure places of it than its own floor did (per spawn type,
// treasures on the ground and carried ones, and in alcoves); the room count travels with it.
bool compatible(const FloorData& from, const FloorData& to)
{
	if (!from.eligible || !to.eligible || from.units == nullptr) return false;
	const UnitSetInfo& u = *from.units;
	if ((u.spawns & to.need) != to.need) return false;
	if (to.needCaps && !u.caps) return false;
	if (u.water && !to.waterOk) return false;
	for (size_t t = 0; t < to.carryNeed.size(); t++) {
		if (to.carryNeed[t] > from.carryHave[t]) return false;
	}
	if (to.items > from.items) return false;
	// Ground treasures go to treasure spots or "item" alcoves, so the two share one budget.
	if (to.items + to.capNeed > from.items + from.capHave) return false;
	return true;
}

int pool_of(int course) { return course >= 3 ? 1 : 0; }

void shuffle_treasures(Model& m, std::map<std::string, CaveInfo>& out, uint64_t seed)
{
	for (int pool = 0; pool < 2; pool++) {
		std::vector<std::pair<FloorRef, size_t>> slots;
		std::vector<Treasure> values;
		std::set<std::string> seenFiles;
		for (const StageCave& sc : m.caves) {
			if (pool_of(sc.course) != pool || !seenFiles.insert(sc.file).second) continue;
			const CaveInfo& cave = m.vanilla.at(sc.file);
			for (size_t f = 0; f < cave.floors.size(); f++) {
				for (size_t i = 0; i < cave.floors[f].items.size(); i++) {
					if (!movable_item(cave, f, i)) continue;
					slots.push_back({{sc.file, f}, i});
					values.push_back({cave.item_name(f, i), cave.item_weight(f, i)});
				}
			}
		}
		Rng rng(seed, kStreamTreasures * 16 + static_cast<uint64_t>(pool));
		rng.shuffle(values);
		for (size_t k = 0; k < slots.size(); k++) {
			CaveInfo& cave = out.at(slots[k].first.file);
			cave.set_item(slots[k].first.floor, slots[k].second, values[k].name, values[k].weight);
		}
	}
	// Every guaranteed treasure must fit under the floor's item maximum (RandItemUnit::getItemUnit
	// places weight/10 of each before the random ones, up to f003).
	for (auto& [file, cave] : out) {
		for (size_t f = 0; f < cave.floors.size(); f++) {
			int sum = 0;
			for (size_t i = 0; i < cave.floors[f].items.size(); i++) sum += guaranteed(cave.item_weight(f, i));
			// (Only where the shuffle asks for more than the floor had: the original files stay as they are.)
			int sumBefore = 0;
			const CaveInfo& orig = m.vanilla.at(file);
			for (size_t i = 0; f < orig.floors.size() && i < orig.floors[f].items.size(); i++) sumBefore += guaranteed(orig.item_weight(f, i));
			if (cave.get_int(f, "f003") < sum && sum > sumBefore) cave.set(f, "f003", std::to_string(sum));
		}
	}
}

// A random perfect matching of layouts to floors (the original arrangement is always one, so it
// exists): Kuhn's augmenting paths, with slots and candidates in random order.
std::map<FloorRef, FloorRef> shuffle_layouts(const Model& m, uint64_t seed)
{
	std::vector<size_t> elig;
	for (size_t i = 0; i < m.floors.size(); i++) {
		if (m.floors[i].eligible) elig.push_back(i);
	}
	const size_t n = elig.size();
	Rng rng(seed, kStreamLayouts);
	std::vector<std::vector<size_t>> cand(n); // slot -> layouts (indices into elig)
	for (size_t s = 0; s < n; s++) {
		for (size_t l = 0; l < n; l++) {
			if (compatible(m.floors[elig[l]], m.floors[elig[s]])) cand[s].push_back(l);
		}
		rng.shuffle(cand[s]);
	}
	std::vector<size_t> order(n);
	for (size_t s = 0; s < n; s++) order[s] = s;
	rng.shuffle(order);
	constexpr size_t kNone = static_cast<size_t>(-1);
	std::vector<size_t> owner(n, kNone); // layout -> slot
	std::vector<char> visited;
	std::function<bool(size_t)> augment = [&](size_t s) -> bool {
		for (size_t l : cand[s]) {
			if (visited[l]) continue;
			visited[l] = 1;
			if (owner[l] == kNone || augment(owner[l])) {
				owner[l] = s;
				return true;
			}
		}
		return false;
	};
	for (size_t s : order) {
		visited.assign(n, 0);
		augment(s);
	}
	std::map<FloorRef, FloorRef> from;
	for (size_t l = 0; l < n; l++) {
		// owner is complete: the identity matching exists, so Kuhn finds a perfect one.
		const size_t s = owner[l] == kNone ? l : owner[l];
		from[m.floors[elig[s]].ref] = m.floors[elig[l]].ref;
	}
	return from;
}

std::string join(const std::vector<std::string>& v, const char* sep)
{
	std::string out;
	for (size_t i = 0; i < v.size(); i++) out += (i ? sep : "") + v[i];
	return out;
}

std::string spoiler_text(const Model& m, const Config& config, const std::map<std::string, CaveInfo>& out,
                         const Result& r)
{
	std::string s;
	s += "Moonsprout randomizer spoiler log\n";
	s += "Permalink: " + encode_permalink(config) + "\n";
	s += "Seed: " + std::to_string(config.seed) + "\n";
	s += std::string("Options: treasures ") + (config.options.treasures ? "on" : "off") + ", cave layouts " +
	     (config.options.layouts ? "on" : "off") + ", onions " + (config.options.onions ? "on (experimental)" : "off") +
	     "\n";
	int lastCourse = -1;
	std::set<std::string> seen;
	for (const StageCave& sc : m.caves) {
		if (!seen.insert(sc.file).second) continue;
		if (sc.course != lastCourse) {
			s += "\n== " + std::string(course_name(sc.course)) + " ==\n";
			lastCourse = sc.course;
		}
		const CaveInfo& cave = out.at(sc.file);
		s += "\n" + sc.id + " (" + sc.file + ", " + std::to_string(sc.treasures) + " treasures)\n";
		for (size_t f = 0; f < cave.floors.size(); f++) {
			s += "  Sublevel " + std::to_string(f + 1) + ": " + cave.get(f, "f008") + " (light " + cave.get(f, "f009") +
			     ", sky " + cave.get(f, "f00A") + ")";
			auto it = r.layoutFrom.find({sc.file, f});
			if (it != r.layoutFrom.end() && !(it->second == FloorRef{sc.file, f})) {
				s += ", from " + it->second.file + " sublevel " + std::to_string(it->second.floor + 1);
			}
			s += "\n";
			std::vector<std::string> items;
			for (size_t i = 0; i < cave.floors[f].items.size(); i++) items.push_back(cave.item_name(f, i));
			s += "    treasures: " + (items.empty() ? std::string("none") : join(items, ", ")) + "\n";
		}
	}
	s += "\nOnions: red in the Valley of Repose; ";
	s += r.onionsSwapped ? "yellow in Awakening Wood, blue in Perplexing Pool (swapped)\n"
	                     : "blue in Awakening Wood, yellow in Perplexing Pool (as in the original game)\n";
	return s;
}

bool same_teki(const TekiEntry& a, const TekiEntry& b)
{
	return a.name == b.name && a.weight == b.weight && a.type == b.type;
}

} // namespace

const char* course_name(int course)
{
	switch (course) {
	case 0: return "Valley of Repose";
	case 1: return "Awakening Wood";
	case 2: return "Perplexing Pool";
	case 3: return "Wistful Wild";
	default: return "Unknown area";
	}
}

std::optional<Result> randomize(const Input& in, const Config& config, std::string* error)
{
	auto model = build_model(in, error);
	if (!model) return std::nullopt;
	Model& m = *model;
	std::map<std::string, CaveInfo> out = m.vanilla;
	Result r;

	if (config.options.treasures) shuffle_treasures(m, out, config.seed);
	if (config.options.layouts) {
		r.layoutFrom = shuffle_layouts(m, config.seed);
		for (const auto& [to, from] : r.layoutFrom) {
			const Bundle& b = m.floors[m.index.at(from)].bundle;
			for (size_t k = 0; k < std::size(kLayoutParams); k++) out.at(to.file).set(to.floor, kLayoutParams[k], b[k]);
		}
	}
	// Only the yellow and blue Onions can move: the red one is Louie's find on day 1 in the Valley of
	// Repose (navi_demoCheck.cpp). With the option on, they always trade places.
	r.onionsSwapped = config.options.onions;

	for (const auto& [file, cave] : out) {
		const std::string text = cave.write();
		if (text != m.vanilla.at(file).doc.original()) r.files[file] = text;
	}
	r.spoiler = spoiler_text(m, config, out, r);

	const auto problems = check(in, config, r);
	if (!problems.empty()) {
		if (error) *error = "completability check failed: " + problems.front();
		return std::nullopt;
	}
	return r;
}

std::vector<std::string> check(const Input& in, const Config& config, const Result& result)
{
	std::vector<std::string> bad;
	std::string why;
	auto model = build_model(in, &why);
	if (!model) return {why};
	const Model& m = *model;

	std::map<std::string, CaveInfo> out;
	for (const auto& [file, cave] : m.vanilla) {
		auto it = result.files.find(file);
		if (it == result.files.end()) {
			out.emplace(file, cave);
			continue;
		}
		auto parsed = parse_caveinfo(it->second, &why);
		if (!parsed) {
			bad.push_back(file + " does not parse: " + why);
			continue;
		}
		out.emplace(file, std::move(*parsed));
	}
	for (const auto& [file, text] : result.files) {
		if (!m.vanilla.count(file)) bad.push_back(file + " is not a story cave");
	}
	if (!bad.empty()) return bad;

	std::multiset<Treasure> before[2], after[2];
	std::multiset<Bundle> bundlesBefore, bundlesAfter;
	std::set<FloorRef> sources;
	std::set<std::string> seen;
	for (const StageCave& sc : m.caves) {
		if (!seen.insert(sc.file).second) continue;
		const CaveInfo& a = m.vanilla.at(sc.file);
		const CaveInfo& b = out.at(sc.file);
		const std::string where = sc.file;
		if (a.floors.size() != b.floors.size()) {
			bad.push_back(where + ": floor count changed");
			continue;
		}
		int itemsA = 0, itemsB = 0;
		for (size_t f = 0; f < a.floors.size(); f++) {
			const std::string at = where + " sublevel " + std::to_string(f + 1);
			const Floor& fa = a.floors[f];
			const Floor& fb = b.floors[f];
			bool sameContent = fa.teki.size() == fb.teki.size() && fa.gates.size() == fb.gates.size() &&
			                   fa.caps.size() == fb.caps.size() && fa.items.size() == fb.items.size();
			for (size_t i = 0; sameContent && i < fa.teki.size(); i++) sameContent = same_teki(fa.teki[i], fb.teki[i]);
			for (size_t i = 0; sameContent && i < fa.gates.size(); i++) {
				sameContent = fa.gates[i].name == fb.gates[i].name && fa.gates[i].weight == fb.gates[i].weight;
			}
			for (size_t i = 0; sameContent && i < fa.caps.size(); i++) {
				sameContent = fa.caps[i].empty == fb.caps[i].empty && same_teki(fa.caps[i].teki, fb.caps[i].teki);
			}
			if (!sameContent) bad.push_back(at + ": enemies, gates, caps or the treasure count changed");
			const int pool = pool_of(sc.course);
			int sum        = 0;
			int sumBefore  = 0;
			for (size_t i = 0; i < fa.items.size(); i++) {
				before[pool].insert({a.item_name(f, i), a.item_weight(f, i)});
				sumBefore += guaranteed(a.item_weight(f, i));
			}
			for (size_t i = 0; i < fb.items.size(); i++) {
				after[pool].insert({b.item_name(f, i), b.item_weight(f, i)});
				sum += guaranteed(b.item_weight(f, i));
				const bool movable = i < fa.items.size() && movable_item(a, f, i);
				if (!movable && i < fa.items.size() &&
				    (a.item_name(f, i) != b.item_name(f, i) || a.item_weight(f, i) != b.item_weight(f, i))) {
					bad.push_back(at + ": " + a.item_name(f, i) + " must not move");
				}
				if (movable && !(b.item_weight(f, i) == 10 && movable_item(b, f, i))) {
					bad.push_back(at + ": " + b.item_name(f, i) + " cannot go here");
				}
			}
			itemsA += static_cast<int>(fa.items.size());
			itemsB += static_cast<int>(fb.items.size());
			// (Only when the floor asks for more than it did: the original files are as they are.)
			if (b.get_int(f, "f003") < sum && sum > sumBefore) bad.push_back(at + ": item maximum below its treasures");
			// Every parameter that is not part of a layout stays (f003 may only grow).
			for (const Param& p : fa.params) {
				const bool layout = std::find_if(std::begin(kLayoutParams), std::end(kLayoutParams),
				                                 [&](const char* id) { return p.id == id; }) != std::end(kLayoutParams);
				if (layout) continue;
				if (p.id == "f003") {
					if (b.get_int(f, "f003") < a.get_int(f, "f003")) bad.push_back(at + ": item maximum shrank");
					continue;
				}
				if (a.get(f, p.id) != b.get(f, p.id)) bad.push_back(at + ": " + p.id + " changed");
			}
			const FloorData& d = m.floors[m.index.at({sc.file, f})];
			const Bundle now   = bundle_of(b, f);
			if (!d.eligible) {
				if (now != d.bundle) bad.push_back(at + ": a boss, rest or special floor lost its layout");
				continue;
			}
			bundlesBefore.insert(d.bundle);
			bundlesAfter.insert(now);
			auto from = result.layoutFrom.find(d.ref);
			const FloorRef src = from == result.layoutFrom.end() ? d.ref : from->second;
			auto si            = m.index.find(src);
			if (si == m.index.end()) {
				bad.push_back(at + ": layout from an unknown floor");
				continue;
			}
			const FloorData& s = m.floors[si->second];
			if (s.bundle != now) bad.push_back(at + ": layout does not match its source");
			if (!sources.insert(src).second) bad.push_back(at + ": a layout is used twice");
			if (!compatible(s, d)) bad.push_back(at + ": layout from " + src.file + " cannot hold this floor");
		}
		if (itemsA != itemsB) bad.push_back(where + ": treasure count changed");
	}
	for (int pool = 0; pool < 2; pool++) {
		if (before[pool] != after[pool]) bad.push_back(std::string("treasure pool ") + (pool ? "Wistful Wild" : "courses 0-2") +
		                                               " lost or gained a treasure");
	}
	if (bundlesBefore != bundlesAfter) bad.push_back("the set of layouts changed");
	if (!config.options.layouts && !result.layoutFrom.empty()) {
		for (const auto& [to, from] : result.layoutFrom) {
			if (!(to == from)) bad.push_back("layouts moved with the option off");
		}
	}
	if (!config.options.treasures) {
		for (const auto& [file, cave] : out) {
			const CaveInfo& a = m.vanilla.at(file);
			for (size_t f = 0; f < a.floors.size(); f++) {
				for (size_t i = 0; i < a.floors[f].items.size(); i++) {
					if (a.item_name(f, i) != cave.item_name(f, i)) bad.push_back("treasures moved with the option off");
				}
			}
		}
	}
	if (result.onionsSwapped && !config.options.onions) bad.push_back("onions moved with the option off");
	return bad;
}

} // namespace mppm::rando
