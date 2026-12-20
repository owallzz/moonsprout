// BitFlag<T> save serialization self-test: `ninja -C build-pc p2bitflag_test`, then run it.
// The game writes BitFlag fields with readBytes/writeBytes in the GameCube's byte order (big
// endian), so a .gci from a GameCube or Dolphin and one from the PC port must read the same.
// Built like the game (TARGET_PC, types.h first), with a vector-backed Stream instead of
// src/sysCommonU/stream.cpp: only the byte calls BitFlag uses are defined here.
#include "BitFlag.h"

#include <cstdio>
#include <cstring>
#include <vector>

// The Stream members BitFlag reaches, minus text mode (never used for these fields).
u8 Stream::readByte()
{
	u8 b = 0;
	read(&b, 1);
	return b;
}
void Stream::writeByte(u8 c) { write(&c, 1); }
bool Stream::eof() { return false; }
u32 Stream::getPending() { return 0; }

namespace {

struct VecStream : Stream {
	std::vector<u8> bytes;
	size_t at = 0;
	void read(void* out, int n) override
	{
		for (int i = 0; i < n; i++) {
			static_cast<u8*>(out)[i] = at < bytes.size() ? bytes[at++] : 0;
		}
	}
	void write(void* in, int n) override
	{
		bytes.insert(bytes.end(), static_cast<u8*>(in), static_cast<u8*>(in) + n);
	}
};

int g_failures = 0;
void check(bool ok, const char* what)
{
	if (!ok) {
		std::fprintf(stderr, "FAIL: %s\n", what);
		g_failures++;
	}
}

} // namespace

int main()
{
	// set() and writeBytes: a CourseState-style BitFlag<u16> with bits 0 and 9 set is 0x0201,
	// written big-endian as 02 01.
	{
		BitFlag<u16> f;
		f.set(0x0001);
		f.set(0x0200);
		VecStream out;
		f.writeBytes(out);
		check(out.bytes.size() == 2 && out.bytes[0] == 0x02 && out.bytes[1] == 0x01, "u16 set() writes big-endian");
	}
	// readBytes of GameCube bytes, then isSet().
	{
		VecStream in;
		in.bytes = { 0x80, 0x04 }; // 0x8004
		BitFlag<u16> f;
		f.readBytes(in);
		check(f.typeView == 0x8004, "u16 readBytes reads big-endian");
		check(f.isSet(0x8000) && f.isSet(0x0004) && !f.isSet(0x0001), "u16 isSet after readBytes");
	}
	// setBit / isBitSet agree with typeView and with the GameCube byte layout.
	{
		BitFlag<u16> f;
		f.setBit(0);
		f.setBit(12);
		check(f.typeView == 0x1001, "u16 setBit(n) is bit n of the value");
		check(f.isBitSet(12) && f.isBitSet(0) && !f.isBitSet(1), "u16 isBitSet");
		VecStream out;
		f.writeBytes(out);
		check(out.bytes.size() == 2 && out.bytes[0] == 0x10 && out.bytes[1] == 0x01, "u16 setBit writes big-endian");
	}
	// Round trip for u32.
	{
		BitFlag<u32> f;
		f.typeView = 0x12345678;
		VecStream s;
		f.writeBytes(s);
		check(s.bytes == std::vector<u8>({ 0x12, 0x34, 0x56, 0x78 }), "u32 writes big-endian");
		BitFlag<u32> g;
		g.readBytes(s);
		check(g.typeView == 0x12345678, "u32 round trip");
	}
	if (g_failures != 0) {
		std::fprintf(stderr, "p2bitflag_test: %d failure(s)\n", g_failures);
		return 1;
	}
	std::printf("p2bitflag_test: ok\n");
	return 0;
}
