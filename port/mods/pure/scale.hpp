#pragma once
// Data-mod overlay: the "scale" key of mod.json (docs/mods/README.md section 5a). A mod multiplies
// numbers in one of the game's parameter files, read from the player's own disc when the game starts,
// so it needs no copy of the file. Pure: no Aurora, SDL or p2_net. Integer arithmetic only, so every
// system computes the same text.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::mods::pure {

constexpr uint32_t kMaxScaleMilli = 100000; // x100
constexpr int kMaxScaleGroup      = 16;

struct ScaleValue {
	int group = 0;      // 1-based { } block of the file
	std::string id;     // "fp00"
	uint32_t milli = 0; // the multiplier in thousandths, 1..kMaxScaleMilli
};

// The rule of one file as text: what the mods hash covers in place of file bytes. The values must be
// sorted by group, then id.
std::string scale_rule_text(const std::vector<ScaleValue>& values);

// Applies `values` to a parameter file: { } blocks of "{id} size value" entries that end with {_eof},
// with # comments. Only the numbers change; every other byte is kept. A number without a decimal
// point stays a whole number (rounded to the nearest). False, with one sentence in *error, when the
// text is not such a file or lacks one of the values.
bool apply_scale(std::string_view text, const std::vector<ScaleValue>& values, std::string* out, std::string* error);

} // namespace mppm::mods::pure
