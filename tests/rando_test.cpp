// Seeded randomizer (port/rando/pure/, docs/RANDOMIZER.md): PRNG, permalinks, the file readers and
// the shuffles, on small made-up files (no game data). `cmake --build build-pc --target rando_test`,
// then run it (or `ctest -L unit`). Exit 0 on pass.
#include "rando/pure/caveinfo.hpp"
#include "rando/pure/gamedata.hpp"
#include "rando/pure/permalink.hpp"
#include "rando/pure/prng.hpp"
#include "rando/pure/rando.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace mppm::rando;

static int sFailures = 0;

#define CHECK(cond)                                                                                \
	do {                                                                                           \
		if (!(cond)) {                                                                             \
			std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);          \
			++sFailures;                                                                           \
		}                                                                                          \
	} while (0)

// ---- PRNG -----------------------------------------------------------------------------------

static void test_prng()
{
	// splitmix64 reference outputs for seed 1234567 (Vigna's splitmix64.c).
	SplitMix64 sm(1234567);
	CHECK(sm.next() == 6457827717110365317ull);
	CHECK(sm.next() == 3203168211198807973ull);
	CHECK(sm.next() == 9817491932198370423ull);
	CHECK(sm.next() == 4593380528125082431ull);
	CHECK(sm.next() == 16408922859458223821ull);

	// xoshiro256** reference outputs for the state {1, 2, 3, 4}.
	Rng x = Rng::from_state(1, 2, 3, 4);
	CHECK(x.next() == 11520ull);
	CHECK(x.next() == 0ull);
	CHECK(x.next() == 1509978240ull);
	CHECK(x.next() == 1215971899390074240ull);

	// Seeding is ours: pinned so a compiler or library change cannot move every seed's game.
	Rng a(42), b(42), c(42, 1);
	const uint64_t first = a.next();
	CHECK(first == b.next());
	CHECK(first != c.next());
	CHECK(first == 0x15780b2e0c2ec716ull);

	Rng r(7);
	for (uint64_t n : {1ull, 2ull, 3ull, 10ull, 1000ull, (1ull << 63) + 5}) {
		for (int i = 0; i < 200; i++) CHECK(r.below(n) < n);
	}
	CHECK(r.below(0) == 0);

	std::vector<int> v(50);
	for (int i = 0; i < 50; i++) v[i] = i;
	Rng s1(99), s2(99);
	std::vector<int> v1 = v, v2 = v;
	s1.shuffle(v1);
	s2.shuffle(v2);
	CHECK(v1 == v2);
	CHECK(v1 != v);
	std::vector<int> sorted = v1;
	std::sort(sorted.begin(), sorted.end());
	CHECK(sorted == v);
}

// ---- Permalinks -----------------------------------------------------------------------------

// Encodes 12 raw bytes the way encode_permalink does, for crafted bad permalinks.
static std::string raw_permalink(const uint8_t b[12])
{
	static const char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
	std::string out = "MSR1-";
	for (int d = 0; d < 20; d++) {
		const int bitPos = (19 - d) * 5;
		int v            = 0;
		for (int k = 4; k >= 0; k--) {
			const int bit = bitPos + k;
			v = (v << 1) | (bit < 96 ? (b[11 - bit / 8] >> (bit % 8)) & 1 : 0);
		}
		if (d > 0 && d % 5 == 0) out += '-';
		out += kAlphabet[v];
	}
	return out;
}

static void with_crc(uint8_t b[12])
{
	const uint16_t crc = crc16(b, 10);
	b[10] = static_cast<uint8_t>(crc >> 8);
	b[11] = static_cast<uint8_t>(crc);
}

static void test_permalink()
{
	// CRC-16/CCITT-FALSE check value.
	CHECK(crc16(reinterpret_cast<const uint8_t*>("123456789"), 9) == 0x29B1);

	const Config configs[] = {
	    {0, {true, true, false}},
	    {1, {true, false, false}},
	    {0xFFFFFFFFFFFFFFFFull, {false, true, true}},
	    {0x0123456789ABCDEFull, {true, true, true}},
	    {987654321, {false, false, true}},
	};
	for (const Config& c : configs) {
		const std::string p = encode_permalink(c);
		CHECK(p.size() == 5 + 20 + 3);
		CHECK(p.rfind("MSR1-", 0) == 0);
		auto back = decode_permalink(p);
		CHECK(back.has_value() && *back == c);
		// Any case, no dashes, spaces, and the Crockford look-alikes (O for 0, L for 1).
		std::string loose = "msr1 ";
		for (char ch : p.substr(5)) {
			if (ch == '-') continue;
			loose += static_cast<char>(ch == '0' ? 'o' : ch == '1' ? 'l' : std::tolower(static_cast<unsigned char>(ch)));
		}
		auto back2 = decode_permalink("  " + loose + " ");
		CHECK(back2.has_value() && *back2 == c);
	}
	CHECK(encode_permalink({5, {true, true, false}}) != encode_permalink({6, {true, true, false}}));

	std::string why;
	CHECK(!decode_permalink("", &why));
	CHECK(!decode_permalink("hello", &why));
	CHECK(!decode_permalink("MSR2-00000-00000-00000-00000", &why));
	const std::string good = encode_permalink({1234, {true, true, false}});
	CHECK(!decode_permalink(good.substr(0, good.size() - 1), &why));      // too short
	CHECK(!decode_permalink(good + "0", &why));                          // too long
	std::string badChar = good;
	badChar[6] = 'U';                                                    // not a Crockford digit
	CHECK(!decode_permalink(badChar, &why));
	std::string flipped = good;
	flipped[8] = flipped[8] == '2' ? '3' : '2';                          // checksum
	CHECK(!decode_permalink(flipped, &why) && why.find("checksum") != std::string::npos);

	uint8_t b[12] = {1, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	with_crc(b);
	CHECK(decode_permalink(raw_permalink(b)).has_value());
	b[0] = 2; // version 2
	with_crc(b);
	CHECK(!decode_permalink(raw_permalink(b)));
	b[0] = 1;
	b[1] = 8; // unknown option bit
	with_crc(b);
	CHECK(!decode_permalink(raw_permalink(b)));
	b[1] = 0; // nothing on
	with_crc(b);
	CHECK(!decode_permalink(raw_permalink(b)));

	CHECK(seed_from_text("12345") == 12345ull);
	CHECK(seed_from_text("  42 ") == 42ull);
	CHECK(seed_from_text("18446744073709551615") == 18446744073709551615ull);
	CHECK(seed_from_text("18446744073709551616").has_value());           // too big: hashed
	CHECK(seed_from_text("18446744073709551616") != 0ull);
	CHECK(seed_from_text("hello") == seed_from_text(" hello "));
	CHECK(seed_from_text("hello") != seed_from_text("Hello"));
	CHECK(!seed_from_text("").has_value());
	CHECK(!seed_from_text("   ").has_value());
}

// ---- Made-up game files ---------------------------------------------------------------------

struct FakeFloor {
	std::string units;          // f008
	int beta = 0;               // f012: 0 normal, 1 boss, 2 rest
	int escape = 0;             // f007
	std::vector<std::string> items; // "name" (weight 10) or "name@weight"
	std::vector<std::pair<std::string, int>> teki; // name, type
	bool cap = false;
	int last = -1; // f001 when the entry covers more sublevels than its own
};

static std::string fake_cave(const std::vector<FakeFloor>& floors)
{
	std::string t = "# CaveInfo (made up for rando_test)\r\n{\r\n\t{c000} 4 " + std::to_string(floors.size()) +
	                " \t# floors\r\n\t{_eof} \r\n}\r\n" + std::to_string(floors.size()) + " # FloorInfo\r\n";
	for (size_t i = 0; i < floors.size(); i++) {
		const FakeFloor& f = floors[i];
		const std::string n = std::to_string(i);
		t += "{\r\n";
		t += "\t{f000} 4 " + n + " \t# first\r\n\t{f001} 4 " + (f.last >= 0 ? std::to_string(f.last) : n) + " \t# last\r\n";
		t += "\t{f002} 4 5 \t# enemies\r\n\t{f003} 4 " + std::to_string(f.items.size()) + " \t# items\r\n";
		t += "\t{f004} 4 0 \r\n\t{f014} 4 0 \r\n\t{f005} 4 3 \r\n\t{f006} 4 0.500000 \r\n";
		t += "\t{f007} 4 " + std::to_string(f.escape) + " \r\n";
		t += "\t{f008} -1 " + f.units + " \r\n\t{f009} -1 light_" + f.units + ".ini \r\n\t{f00A} -1 sky_" + f.units + " \r\n";
		t += "\t{f010} 4 0 \r\n\t{f011} 4 0 \r\n\t{f012} 4 " + std::to_string(f.beta) + " \r\n\t{f013} 4 0 \r\n";
		t += "\t{f015} 4 1 \r\n\t{f016} 4 0.000000 \r\n\t{_eof} \r\n}\r\n";
		t += "# TekiInfo\r\n{\r\n\t" + std::to_string(f.teki.size()) + " \t# num\r\n";
		for (const auto& [name, type] : f.teki) t += "\t" + name + " 10 \t# weight\r\n\t" + std::to_string(type) + " \t# type\r\n";
		t += "}\r\n# ItemInfo\r\n{\r\n\t" + std::to_string(f.items.size()) + " \t# num\r\n";
		for (const std::string& it : f.items) {
			const size_t at = it.find('@');
			t += "\t" + it.substr(0, at) + " " + (at == std::string::npos ? "10" : it.substr(at + 1)) + " \t# weight\r\n";
		}
		t += "}\r\n# GateInfo\r\n{\r\n\t1 \t# num\r\n\tgate_a 100.0 10 \r\n}\r\n";
		t += "# CapInfo\r\n{\r\n\t" + std::string(f.cap ? "1" : "0") + " \t# num\r\n";
		if (f.cap) t += "\t0 \r\n\tCapEnemy 10 \r\n\t0 \r\n";
		t += "}\r\n";
	}
	return t;
}

static std::string fake_stages()
{
	std::string t = "# made-up stages.txt\r\n5 # number of courses\r\n";
	const char* names[] = {"valley", "wood", "pool", "wild", "testmap"};
	const std::vector<std::vector<std::string>> caves = {
	    {"{a_01} 4 cave_a1.txt", "{a_02} 6 cave_a2.txt", "{test} 0 caveinfo.txt"},
	    {"{b_01} 5 cave_b1.txt", "{test} 0 caveinfo.txt"},
	    {"{c_01} 5 cave_c1.txt"},
	    {"{d_01} 4 cave_d1.txt", "{d_02} 2 cave_d2.txt"},
	    {"{tuci} 0 1"},
	};
	for (int c = 0; c < 5; c++) {
		t += "{\r\n\tname\t" + std::string(names[c]) + "\r\n\tfolder\tx/y\r\n\tstart\t1 2 3\r\n\tstartangle\t90\r\n\tend\r\n";
		t += "\t2\r\n\t\t0-1.txt 0 1 1\r\n\t\t1-2.txt 1 2 2\r\n\t0\r\n";
		t += "\t" + std::to_string(caves[c].size()) + "\r\n";
		for (const std::string& line : caves[c]) t += "\t\t" + line + "\r\n";
		t += "\t7\r\n}\r\n";
	}
	return t;
}

static UnitSetInfo unit(uint32_t spawns, bool caps, bool water)
{
	UnitSetInfo u;
	u.known  = true;
	u.spawns = spawns;
	u.caps   = caps;
	u.water  = water;
	return u;
}

constexpr uint32_t kAll = 0x1d7; // 0 1 2 4 6 7 8

static Input fake_input()
{
	Input in;
	in.courses = *parse_stages(fake_stages());
	in.caveinfo["cave_a1.txt"] = fake_cave({
	    {"u_dry1.txt", 0, 0, {"t_ring", "map01", "t_cup"}, {{"Bug", 0}}}, // map01 opens the next area: fixed
	    {"u_dry2.txt", 0, 1, {"t_coin"}, {{"Bug", 1}}, true},
	    {"u_boss.txt", 1, 1, {}, {{"Boss_t_crown", 8}}},
	});
	in.caveinfo["cave_a2.txt"] = fake_cave({
	    {"u_dry3.txt", 0, 0, {"t_shell", "t_key"}, {{"Bug", 0}}},
	    {"u_rest.txt", 2, 1, {}, {}},
	    {"u_dry4.txt", 0, 0, {"t_pearl"}, {{"Bug", 0}}},
	    {"u_dry5.txt", 0, 1, {"t_bead"}, {{"Frog", 1}}, false, 4}, // sublevels 4-5: its treasure stays
	});
	in.caveinfo["cave_b1.txt"] = fake_cave({
	    {"u_pond1.txt", 0, 0, {"t_lily", "t_stone"}, {{"Fish", 0}}},
	    {"u_dry6.txt", 0, 0, {"t_leaf", "t_twins@20"}, {{"Bug", 0}}}, // two guaranteed: stays
	    {"u_dry7.txt", 0, 1, {"t_cone", "t_nut"}, {{"Bug", 0}}},
	});
	in.caveinfo["cave_c1.txt"] = fake_cave({
	    {"u_small.txt", 0, 0, {"t_bolt"}, {}},
	    {"u_dry8.txt", 0, 0, {"t_gear", "t_spring"}, {{"Bug", 1}}},
	    {"u_pond2.txt", 0, 1, {"t_duck"}, {{"Fish", 0}}},
	});
	in.caveinfo["cave_d1.txt"] = fake_cave({
	    {"u_dry9.txt", 0, 0, {"t_medal", "t_coin2"}, {{"Bug", 0}}},
	    {"u_dry10.txt", 0, 1, {"t_bell"}, {{"Bug", 1}}},
	});
	in.caveinfo["cave_d2.txt"] = fake_cave({
	    {"u_dry11.txt", 0, 0, {"t_doll"}, {{"Bug", 0}}},
	    {"u_dry12.txt", 0, 1, {"t_robot"}, {{"Bug", 0}}},
	});
	for (const char* u : {"u_dry1.txt", "u_dry2.txt", "u_dry3.txt", "u_dry4.txt", "u_dry5.txt", "u_dry6.txt", "u_dry7.txt",
	                      "u_dry8.txt", "u_dry9.txt", "u_dry10.txt", "u_dry11.txt", "u_dry12.txt"}) {
		in.unitSets[u] = unit(kAll, true, false);
	}
	in.unitSets["u_boss.txt"]  = unit(0x193, false, false);
	in.unitSets["u_rest.txt"]  = unit(0x090, false, false);
	in.unitSets["u_pond1.txt"] = unit(kAll, true, true);
	in.unitSets["u_pond2.txt"] = unit(kAll, true, true);
	in.unitSets["u_small.txt"] = unit(0x094, false, false); // no enemy spawns, no alcoves
	return in;
}

static void test_tokenizer_and_caveinfo()
{
	auto toks = tokenize("a b#comment c\r\nd{e}f\t# all comment\ng");
	std::vector<std::string> words;
	const std::string src = "a b#comment c\r\nd{e}f\t# all comment\ng";
	for (const Token& t : toks) words.push_back(src.substr(t.begin, t.end - t.begin));
	CHECK((words == std::vector<std::string>{"a", "b", "d", "e", "f", "g"}));

	const std::string text = fake_cave({{"u_x.txt", 0, 1, {"t_a", "t_b"}, {{"Bug", 0}}, true}, {"u_y.txt", 1, 1, {}, {}}});
	auto cave = parse_caveinfo(text);
	CHECK(cave.has_value());
	if (!cave) return;
	CHECK(cave->write() == text); // untouched: byte for byte
	CHECK(cave->floors.size() == 2);
	CHECK(cave->get(0, "f008") == "u_x.txt");
	CHECK(cave->get_int(1, "f012") == 1);
	CHECK(cave->floors[0].items.size() == 2);
	CHECK(cave->item_name(0, 1) == "t_b");
	CHECK(cave->item_weight(0, 1) == 10);
	CHECK(cave->floors[0].teki.size() == 1 && cave->floors[0].teki[0].type == 0);
	CHECK(cave->floors[0].gates.size() == 1 && cave->floors[0].gates[0].name == "gate_a");
	CHECK(cave->floors[0].caps.size() == 1 && !cave->floors[0].caps[0].empty && cave->floors[0].caps[0].teki.name == "CapEnemy");

	cave->set_item(0, 0, "t_zz", 20);
	CHECK(cave->set(1, "f008", "u_new.txt"));
	CHECK(!cave->set(1, "f999", "x"));
	const std::string edited = cave->write();
	CHECK(edited != text);
	CHECK(edited.find("# CaveInfo (made up for rando_test)") == 0); // comments survive
	auto again = parse_caveinfo(edited);
	CHECK(again && again->item_name(0, 0) == "t_zz" && again->item_weight(0, 0) == 20);
	CHECK(again && again->get(1, "f008") == "u_new.txt" && again->get(0, "f008") == "u_x.txt");
	CHECK(again && again->write() == edited);
	cave->set_item(0, 0, "t_a", 10); // back to the original: no edit left
	cave->set(1, "f008", "u_y.txt");
	CHECK(cave->write() == text);

	CHECK(to_int("42") == 42 && to_int("-5x") == -5 && to_int("0.500000") == 0 && to_int("+7") == 7);
	CHECK(to_int("99999999999999999999") == 2147483647 && to_int("-99999999999") == -2147483647 - 1 && to_int("") == 0);

	std::string why;
	CHECK(!parse_caveinfo(text.substr(0, text.size() / 2), &why));
	CHECK(!why.empty());
	CHECK(!parse_caveinfo("{ {c000} 4 1 {_eof} } 999999 ", &why));
	CHECK(!parse_caveinfo("", &why));
}

static void test_stages()
{
	auto courses = parse_stages(fake_stages());
	CHECK(courses.has_value() && courses->size() == 5);
	if (!courses) return;
	CHECK((*courses)[0].name == "valley" && (*courses)[0].caves.size() == 3);
	CHECK((*courses)[0].caves[1].id == "a_02" && (*courses)[0].caves[1].treasures == 6);
	const auto story = story_caves(*courses);
	CHECK(story.size() == 6); // no test entries, nothing from the fifth course
	for (const StageCave& c : story) CHECK(c.id != "test" && c.course < 4);
	CHECK(!parse_stages("3 { name x end").has_value());
}

// ---- Unit lists and archives ----------------------------------------------------------------

static void put32(std::vector<uint8_t>& b, size_t at, uint32_t v)
{
	b[at] = uint8_t(v >> 24), b[at + 1] = uint8_t(v >> 16), b[at + 2] = uint8_t(v >> 8), b[at + 3] = uint8_t(v);
}
static void put16(std::vector<uint8_t>& b, size_t at, uint16_t v) { b[at] = uint8_t(v >> 8), b[at + 1] = uint8_t(v); }

// A minimal RARC: one folder, `files` as file entries.
static std::vector<uint8_t> fake_rarc(const std::vector<std::pair<std::string, std::string>>& files)
{
	std::string strings = std::string(".\0..\0", 5);
	std::vector<uint16_t> nameOff;
	for (const auto& f : files) {
		nameOff.push_back(static_cast<uint16_t>(strings.size()));
		strings += f.first;
		strings += '\0';
	}
	std::string data;
	std::vector<uint32_t> dataOff;
	for (const auto& f : files) {
		dataOff.push_back(static_cast<uint32_t>(data.size()));
		data += f.second;
		while (data.size() % 32) data += '\0';
	}
	const size_t entries   = files.size() + 2;
	const uint32_t nodeOff = 0x20;           // relative to 0x20
	const uint32_t entOff  = nodeOff + 0x10; // one node
	const uint32_t strOff  = entOff + static_cast<uint32_t>(entries * 0x14);
	const uint32_t infoEnd = strOff + static_cast<uint32_t>(strings.size());
	const uint32_t dOff    = (infoEnd + 31) & ~31u;
	std::vector<uint8_t> b(0x20 + dOff + data.size(), 0);
	std::memcpy(b.data(), "RARC", 4);
	put32(b, 0x04, static_cast<uint32_t>(b.size()));
	put32(b, 0x08, 0x20);
	put32(b, 0x0c, dOff);
	put32(b, 0x20, 1);
	put32(b, 0x24, nodeOff);
	put32(b, 0x28, static_cast<uint32_t>(entries));
	put32(b, 0x2c, entOff);
	put32(b, 0x30, static_cast<uint32_t>(strings.size()));
	put32(b, 0x34, strOff);
	for (size_t i = 0; i < files.size(); i++) {
		const size_t e = 0x20 + entOff + i * 0x14;
		put16(b, e + 0, static_cast<uint16_t>(i));
		put16(b, e + 4, 0x1100);
		put16(b, e + 6, nameOff[i]);
		put32(b, e + 8, dataOff[i]);
		put32(b, e + 12, static_cast<uint32_t>(files[i].second.size()));
	}
	for (size_t k = 0; k < 2; k++) { // "." and ".."
		const size_t e = 0x20 + entOff + (files.size() + k) * 0x14;
		put16(b, e + 0, 0xFFFF);
		put16(b, e + 4, 0x0200);
		put16(b, e + 6, static_cast<uint16_t>(k == 0 ? 0 : 2));
	}
	std::memcpy(b.data() + 0x20 + strOff, strings.data(), strings.size());
	std::memcpy(b.data() + 0x20 + dOff, data.data(), data.size());
	return b;
}

// Yaz0 with literal bytes only (every group flag 0xFF).
static std::vector<uint8_t> fake_yaz0(const std::vector<uint8_t>& raw)
{
	std::vector<uint8_t> out(16, 0);
	std::memcpy(out.data(), "Yaz0", 4);
	put32(out, 4, static_cast<uint32_t>(raw.size()));
	for (size_t i = 0; i < raw.size(); i += 8) {
		out.push_back(0xFF);
		for (size_t k = i; k < i + 8 && k < raw.size(); k++) out.push_back(raw[k]);
	}
	return out;
}

static void test_gamedata()
{
	const std::string units = "# made up\r\n2 # units\r\n{\r\n\t1 \r\n\troom_a \r\n\t2 2 \r\n\t1 \r\n\t0 0 \r\n\t1 \r\n"
	                          "\t0 \r\n\t2 0 0 \r\n\t1 \r\n\t100.0 0 1 \r\n}\r\n{\r\n\t1 \r\n\titem_cap_a \r\n\t1 1 \r\n\t0 \r\n"
	                          "\t0 0 \r\n\t1 \r\n\t0 \r\n\t2 0 0 \r\n\t0 \r\n}\r\n";
	auto list = parse_unit_list(units);
	CHECK(list && list->size() == 2);
	CHECK(list && (*list)[0].folder == "room_a" && (*list)[0].roomType == 1);
	CHECK(list && (*list)[1].folder == "item_cap_a" && (*list)[1].roomType == 0);
	CHECK(!parse_unit_list("3 { 1 room_a 2"));
	// Version 0 has no room flags (PartsView::read).
	auto v0 = parse_unit_list("2 { 0 cap_old 1 1 0 1 0 2 0 0 0 } { 1 room_b 2 2 1 0 0 0 }");
	CHECK(v0 && v0->size() == 2 && (*v0)[0].folder == "cap_old" && (*v0)[1].folder == "room_b" && (*v0)[1].roomType == 1);

	const std::string layout = "# BaseGen file\r\n3 # num gens\r\n{ 7 0 0 0 0 0 1 1 }\r\n{ 4 1 0 1 0 0 1 1 }\r\n"
	                           "{ 1 5 0 5 90 50 1 2 }\r\n";
	CHECK(parse_layout_spawns(layout) == ((1u << 7) | (1u << 4) | (1u << 1)));
	CHECK(!parse_layout_spawns("2 { 7 0 0 0 0 0 1 1 }"));
	CHECK(parse_waterbox_count("0 # type\r\n# CNode\r\n{\r\n\t1 \r\n\t-1 -2 -3 4 5 6 # 0/1\r\n}\r\n") == 1);
	CHECK(parse_waterbox_count("0 # type\r\n{ 0 }") == 0);
	CHECK(parse_waterbox_count("") == 0);
	CHECK(!parse_waterbox_count("0 { 99999999 }").has_value());

	const auto arc = fake_rarc({{"layout.txt", layout}, {"waterbox.txt", "0 { 1 0 0 0 1 1 1 }"}});
	CHECK(archive_file(arc, "layout.txt") == layout);
	CHECK(archive_file(arc, "WATERBOX.TXT").has_value());
	CHECK(!archive_file(arc, "route.txt"));
	const auto packed = fake_yaz0(arc);
	CHECK(archive_file(packed, "layout.txt") == layout);
	std::vector<uint8_t> broken(arc.begin(), arc.begin() + 0x30);
	CHECK(!archive_file(broken, "layout.txt"));
	std::vector<uint8_t> squeezed = arc;
	squeezed[0x20 + 0x30 + 4] |= 0x04; // the first file is compressed inside the archive: not read
	CHECK(!archive_file(squeezed, "layout.txt"));
	CHECK(archive_file(squeezed, "waterbox.txt").has_value());
	bool readable = false;
	CHECK(!archive_file(arc, "route.txt", &readable) && readable);         // just not there
	CHECK(!archive_file(squeezed, "layout.txt", &readable) && !readable);  // there, but compressed
	CHECK(!archive_file(broken, "layout.txt", &readable) && !readable);    // damaged archive
	const auto squeezedInfo = unit_set_info("1 { 1 room_c 1 1 1 0 0 0 }", [&](const std::string&) -> std::optional<std::vector<uint8_t>> {
		return squeezed;
	});
	CHECK(!squeezedInfo.known);

	const auto capArc = fake_rarc({{"waterbox.txt", "0 { 0 }"}}); // caps have no layout.txt
	const auto info = unit_set_info(units, [&](const std::string& folder) -> std::optional<std::vector<uint8_t>> {
		if (folder == "room_a") return fake_yaz0(arc);
		if (folder == "item_cap_a") return capArc;
		return std::nullopt;
	});
	CHECK(info.known && info.caps && info.water);
	CHECK(info.spawns == ((1u << 7) | (1u << 4) | (1u << 2) | (1u << 1))); // the alcove holds treasure
	// A plain cap (not "item...") is no alcove: no CapInfo enemies and no treasure there.
	const auto plain = unit_set_info("1 { 1 cap_plain 1 1 0 0 0 0 }", [&](const std::string&) -> std::optional<std::vector<uint8_t>> {
		return capArc;
	});
	CHECK(plain.known && !plain.caps && plain.spawns == 0 && !plain.water);
	const auto badWater = unit_set_info("1 { 1 cap_plain 1 1 0 0 0 0 }", [&](const std::string&) -> std::optional<std::vector<uint8_t>> {
		return fake_rarc({{"waterbox.txt", "0 { 99999999 }"}});
	});
	CHECK(!badWater.known);
	const auto missing = unit_set_info(units, [](const std::string&) -> std::optional<std::vector<uint8_t>> { return std::nullopt; });
	CHECK(!missing.known);
}

// ---- The shuffles ---------------------------------------------------------------------------

using Placement = std::map<std::string, std::vector<std::vector<std::string>>>; // file -> floor -> items

static Placement placement(const Input& in, const Result& r)
{
	Placement p;
	for (const auto& [file, text] : in.caveinfo) {
		auto it    = r.files.find(file);
		auto cave  = parse_caveinfo(it == r.files.end() ? text : it->second);
		auto& dest = p[file];
		for (size_t f = 0; cave && f < cave->floors.size(); f++) {
			dest.emplace_back();
			for (size_t i = 0; i < cave->floors[f].items.size(); i++) dest.back().push_back(cave->item_name(f, i));
		}
	}
	return p;
}

static std::string layout_of(const Input& in, const Result& r, const std::string& file, size_t floor)
{
	auto it   = r.files.find(file);
	auto cave = parse_caveinfo(it == r.files.end() ? in.caveinfo.at(file) : it->second);
	return cave ? cave->get(floor, "f008") : "";
}

// Guaranteed treasures of a floor in the original files (each entry's weight / 10).
static int item_demand(const Input& in, const FloorRef& at)
{
	auto cave = parse_caveinfo(in.caveinfo.at(at.file));
	int n     = 0;
	for (size_t i = 0; cave && i < cave->floors[at.floor].items.size(); i++) n += cave->item_weight(at.floor, i) / 10;
	return n;
}

static void test_carriers()
{
	const std::set<std::string> enemies{"Kogane", "Wakame_s", "Chappy"};
	CHECK(carries_treasure("Kogane_t_ring", enemies));
	CHECK(carries_treasure("$Kogane_t_ring", enemies) && carries_treasure("$2Chappy_t_cup", enemies));
	CHECK(!carries_treasure("Wakame_s", enemies));       // an enemy whose own name has "_"
	CHECK(carries_treasure("Wakame_s_t_pearl", enemies));
	CHECK(!carries_treasure("Kogane", enemies) && !carries_treasure("Kogane_", enemies));
	CHECK(carries_treasure("Wakame_s", {}));             // no names known: conservative
}

static void test_shuffles()
{
	const Input in = fake_input();
	const Config cfg{12345, {true, true, false}};
	std::string why;
	auto r1 = randomize(in, cfg, &why);
	CHECK(r1.has_value());
	if (!r1) {
		std::fprintf(stderr, "randomize: %s\n", why.c_str());
		return;
	}
	auto r2 = randomize(in, cfg);
	CHECK(r2 && r2->files == r1->files && r2->spoiler == r1->spoiler); // same seed, same game
	CHECK(check(in, cfg, *r1).empty());
	CHECK(r1->spoiler.find(encode_permalink(cfg)) != std::string::npos);
	CHECK(!r1->onionsSwapped);

	// Treasures: each exactly once, in its own pool, with every floor's count unchanged.
	const Placement before = placement(in, Result{});
	std::set<std::string> differentSeeds;
	for (uint64_t seed = 1; seed <= 40; seed++) {
		const Config c{seed, {true, true, false}};
		auto r = randomize(in, c);
		CHECK(r.has_value());
		if (!r) continue;
		CHECK(check(in, c, *r).empty());
		const Placement after = placement(in, *r);
		std::multiset<std::string> poolA[2], poolB[2];
		std::string fingerprint;
		for (const auto& [file, floors] : before) {
			const int pool = file.rfind("cave_d", 0) == 0 ? 1 : 0;
			CHECK(after.at(file).size() == floors.size());
			for (size_t f = 0; f < floors.size(); f++) {
				CHECK(after.at(file)[f].size() == floors[f].size());
				for (const std::string& t : floors[f]) poolA[pool].insert(t);
				for (const std::string& t : after.at(file)[f]) {
					poolB[pool].insert(t);
					fingerprint += t + ",";
				}
			}
			for (size_t f = 0; f < floors.size(); f++) fingerprint += layout_of(in, *r, file, f) + ";";
		}
		CHECK(poolA[0] == poolB[0]);
		CHECK(poolA[1] == poolB[1]);
		differentSeeds.insert(fingerprint);
		// Boss and rest floors keep their layouts; water stays in the water caves (cave_b1, cave_c1).
		CHECK(layout_of(in, *r, "cave_a1.txt", 2) == "u_boss.txt");
		CHECK(layout_of(in, *r, "cave_a2.txt", 1) == "u_rest.txt");
		for (const char* dry : {"cave_a1.txt", "cave_a2.txt", "cave_d1.txt", "cave_d2.txt"}) {
			for (size_t f = 0; f < 4; f++) {
				const std::string u = layout_of(in, *r, dry, f);
				CHECK(u != "u_pond1.txt" && u != "u_pond2.txt");
			}
		}
		// Fixed treasures stay: map01, an entry with two guaranteed, and one on a range of sublevels.
		CHECK(after.at("cave_a1.txt")[0].size() == 3 && after.at("cave_a1.txt")[0][1] == "map01");
		CHECK(after.at("cave_b1.txt")[1].size() == 2 && after.at("cave_b1.txt")[1][1] == "t_twins");
		CHECK(after.at("cave_a2.txt")[3] == std::vector<std::string>{"t_bead"});
		// A layout only goes where no more is asked of it than on its own floor.
		for (const auto& [to, from] : r->layoutFrom) CHECK(item_demand(in, to) <= item_demand(in, from));
		// u_small has no enemy spawns and no alcoves: only cave_c1's first floor can hold it.
		for (const auto& [file, floors] : before) {
			for (size_t f = 0; f < floors.size(); f++) {
				if (layout_of(in, *r, file, f) == "u_small.txt") CHECK(file == "cave_c1.txt" && f == 0);
			}
		}
	}
	CHECK(differentSeeds.size() > 30); // seeds give different games

	// Options off: nothing of that kind moves.
	auto onlyLayouts = randomize(in, {7, {false, true, false}}, &why);
	CHECK(onlyLayouts.has_value());
	if (!onlyLayouts) std::fprintf(stderr, "layouts only: %s\n", why.c_str());
	if (onlyLayouts) CHECK(placement(in, *onlyLayouts) == before);
	auto onlyTreasures = randomize(in, {7, {true, false, false}});
	CHECK(onlyTreasures.has_value());
	if (onlyTreasures) {
		for (const auto& [file, text] : in.caveinfo) {
			auto cave = parse_caveinfo(text);
			for (size_t f = 0; cave && f < cave->floors.size(); f++) CHECK(layout_of(in, *onlyTreasures, file, f) == cave->get(f, "f008"));
		}
		// The layout option does not change where treasures go for the same seed.
		auto both = randomize(in, {7, {true, true, false}});
		CHECK(both && placement(in, *both) == placement(in, *onlyTreasures));
	}
	auto onions = randomize(in, {7, {false, false, true}});
	CHECK(onions && onions->onionsSwapped && onions->files.empty());

	// The check catches a broken result.
	Result bad = *r1;
	auto& [file, text] = *bad.files.begin();
	auto cave = parse_caveinfo(text);
	for (size_t f = 0; cave && f < cave->floors.size(); f++) {
		if (!cave->floors[f].items.empty()) {
			cave->set_item(f, 0, "t_forged", 10); // a treasure that was never in the game
			break;
		}
	}
	text = cave->write();
	CHECK(!check(in, cfg, bad).empty());
	Result atlas = *r1; // the fixed treasure swapped with its neighbour
	{
		auto a1 = parse_caveinfo(atlas.files.count("cave_a1.txt") ? atlas.files["cave_a1.txt"] : in.caveinfo.at("cave_a1.txt"));
		CHECK(a1.has_value());
		if (a1) {
			const std::string other = a1->item_name(0, 0);
			a1->set_item(0, 0, "map01", 10);
			a1->set_item(0, 1, other, 10);
			atlas.files["cave_a1.txt"] = a1->write();
			CHECK(!check(in, cfg, atlas).empty());
		}
	}
	Result truncated = *r1;
	truncated.files.begin()->second.resize(truncated.files.begin()->second.size() / 3);
	CHECK(!check(in, cfg, truncated).empty());

	// A missing cave file is an error, not a crash.
	Input missing = in;
	missing.caveinfo.erase("cave_b1.txt");
	CHECK(!randomize(missing, cfg, &why).has_value() && why.find("cave_b1.txt") != std::string::npos);
}

int main()
{
	test_prng();
	test_permalink();
	test_tokenizer_and_caveinfo();
	test_stages();
	test_gamedata();
	test_carriers();
	test_shuffles();
	if (sFailures != 0) {
		std::fprintf(stderr, "rando_test: %d failure(s)\n", sFailures);
		return 1;
	}
	std::printf("rando_test: ok\n");
	return 0;
}
