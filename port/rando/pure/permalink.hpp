#pragma once
// Seeded randomizer (docs/RANDOMIZER.md): options, seeds and permalinks.
//
// A permalink is "MSR1-" and 20 Crockford base32 digits in groups of five, e.g.
// MSR1-0G5K2-1R9ZQ-T6W4M-8B7CD. It encodes 12 bytes: format version (1), option bits, the 64-bit
// seed (little endian) and a CRC-16/CCITT of the first ten bytes. Anyone with the same permalink and
// the same disc gets the same game.

#include <cstdint>
#include <optional>
#include <string>

namespace mppm::rando {

constexpr uint8_t kPermalinkVersion = 1;

struct Options {
	bool treasures = true; // cave treasures (stand-alone ones) move between story caves
	bool layouts   = true; // cave floor layouts (unit set, lighting, sky box) move between floors
	bool onions    = false; // experimental: the yellow and blue Onions trade places
	bool operator==(const Options&) const = default;
};

struct Config {
	uint64_t seed = 0;
	Options options;
	bool operator==(const Config&) const = default;
};

// "MSR1-XXXXX-XXXXX-XXXXX-XXXXX".
std::string encode_permalink(const Config& config);

// Accepts any case, with or without the dashes and spaces between groups, and the Crockford aliases
// (O for 0, I and L for 1). Rejects a wrong prefix, length, digit, checksum, version, unknown option
// bits and a permalink with no option on. `error` gets a short reason.
std::optional<Config> decode_permalink(const std::string& text, std::string* error = nullptr);

// The seed of the seed text a player typed: up to 20 decimal digits that fit in 64 bits are that
// number; anything else (words, a phrase) is hashed (FNV-1a 64 of the trimmed text). "" has no seed.
std::optional<uint64_t> seed_from_text(const std::string& text);

// CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF).
uint16_t crc16(const uint8_t* data, size_t n);

} // namespace mppm::rando
