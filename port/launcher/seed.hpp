#pragma once
// Seeds the player types in (docs/launcher/SPEEDRUN.md "Set seed"). Shared by everything that wants
// a reproducible run from one value: the speedrun kit's set seed today, a randomizer later. Pure
// code with no game or UI dependency, tested by tests/speedrun_test.cpp.
//
// A seed is a 32-bit value. The text form is what a player types and shares:
//   "0x1A2B3C4D"                 0x and up to eight hex digits: the form format() writes, to share
//   "1A2B3C4D"                   eight hex digits with a letter among them, taken as they are
//   "12345"                      digits only: a decimal number up to 4294967295 ("12345678" too)
//   anything else ("moon")       hashed (FNV-1a 32 over the trimmed text), so words work as seeds
// Leading and trailing spaces are ignored; empty text means "no seed".
//
// Each consumer draws its own values with derive(seed, label, index), so two features (or two cave
// sublevels) seeded from the same value never share a stream. Labels are fixed strings owned by the
// consumer ("cave:<caveinfo file>" for cave layouts); changing one changes every seed made with it.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mppm::seed {

using Seed = uint32_t;

// The seed in text, or nullopt when the text is empty (after trimming).
std::optional<Seed> parse(std::string_view text);

// "0x1A2B3C4D": the form shown to the player and written to logs; parse() reads it back unchanged.
std::string format(Seed seed);

// A seed of its own for one use of the run's seed: label names the use, index tells repeats apart
// (a sublevel number, a round). Stable across versions and platforms.
Seed derive(Seed seed, std::string_view label, uint32_t index = 0);

// The finalizer derive() uses (lowbias32, the same function as p2_rng_mix in port/sdk/msl_compat.c).
uint32_t mix(uint32_t x);
// FNV-1a 32.
uint32_t hash(std::string_view text);

} // namespace mppm::seed
