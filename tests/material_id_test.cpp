// p2_material_id.h: the number that keeps two materials apart when J3D sorts what it draws.
#include "p2_material_id.h"

#include <cstdio>
#include <fstream>
#include <string>

static int sFailed = 0;

static void check(bool ok, const std::string& what)
{
	if (ok) return;
	sFailed++;
	std::printf("FAIL %s\n", what.c_str());
}

int main(int argc, char** argv)
{
	// The GameCube's own addresses give the number they always gave.
	check(p2_material_id((uintptr_t)0x80543210) == 0x80543210u >> 4, "a GameCube address changed its ID");

	// Wherever the game's memory lands, no flag bit is set, with the largest material index added as well.
	for (int bit = 0; bit < 48; bit++) {
		const uintptr_t address = (uintptr_t)1 << bit;
		for (const uintptr_t a : {address, address - 1, address | 0x7FF000000000}) {
			check(((p2_material_id(a) + 0xFFFF) & kP2MaterialFlagBits) == 0, "flag bits set by an address with bit " + std::to_string(bit));
		}
	}
	// The block of memory that showed it: bits 34 and 35 of the address become the flags.
	for (uintptr_t top = 0; top < 4; top++) {
		check((p2_material_id(0x1A000000000 | top << 34) & kP2MaterialFlagBits) == 0, "flag bits set by bits 34 and 35");
	}
	// Neighbours in the game's 256 MiB stay different, also where the kept bits wrap.
	const uintptr_t base = 0x1A3FFF00000;
	for (uintptr_t i = 1; i < 100000; i++) {
		if (p2_material_id(base + i * 16) != p2_material_id(base)) continue;
		check(false, "two materials share an ID");
		break;
	}

	// The model loader takes every ID from an address through this function.
	std::ifstream loader(argc > 1 ? argv[1] : "src/JSystem/J3D/J3DModelLoader.cpp");
	int places = 0, line = 0;
	for (std::string text; std::getline(loader, text);) {
		line++;
		const size_t to = text.find("mDiffFlag");
		if (to == std::string::npos || text.find("(uptr)", to) == std::string::npos) continue;
		places++;
		check(text.find("PC_SWITCH(", to) != std::string::npos && text.find("p2_material_id(", to) != std::string::npos,
		      "J3DModelLoader.cpp:" + std::to_string(line) + " puts a raw address in mDiffFlag");
	}
	check(places > 0, "J3DModelLoader.cpp was not read");

	std::printf("material_id_test: %s, %d places in the loader\n", sFailed ? "FAILED" : "passed", places);
	return sFailed ? 1 : 0;
}
