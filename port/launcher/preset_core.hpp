#pragma once
// The preset file format (docs/launcher/PRESETS.md), apart from the settings themselves: pure code
// with no settings, game or UI dependency, tested by tests/preset_test.cpp.
//
//   { "format": "moonsprout-preset", "version": 1, "name": "Any% race", "app": "1.2.0",
//     "settings": { "video.frameRate": "display", "cheat.pikminLimit": 100, ... } }
//
// Preset files come from other people, so parse() trusts nothing: size, version, shape, number of
// settings and text are all checked here, and presets.hpp then only takes the keys it knows and
// shares, each through its var's own type and range.

#include <nlohmann/json.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace mppm::presets {

inline constexpr int kFormatVersion      = 1;
inline constexpr size_t kMaxFileBytes    = 64 * 1024;
inline constexpr size_t kMaxSettings     = 512;
inline constexpr size_t kMaxKeyBytes     = 64;
inline constexpr size_t kMaxTextBytes    = 512; // one text value (a seed is at most 64 characters)
inline constexpr size_t kMaxNameChars    = 40;  // code points

struct Preset {
    std::string name;
    std::string app;                                    // the version that wrote it, for display
    nlohmann::json settings = nlohmann::json::object(); // key -> bool, number or text
};

struct ParseResult {
    std::optional<Preset> preset;
    std::string error; // one sentence for the player when there is no preset
};

ParseResult parse(std::string_view bytes);
std::string serialize(const Preset& preset);

// Whether parse() takes `text` as a value: valid UTF-8, no control or text-direction characters, not
// longer than kMaxTextBytes.
bool valid_text(std::string_view text);
// A name safe to show and keep: valid UTF-8 without control or text-direction characters, trimmed,
// at most kMaxNameChars code points; "Preset" when nothing is left.
std::string clean_name(std::string_view name);
// The name as a file name without extension: lower-case ASCII letters, digits and dashes, never
// empty and never a name Windows reserves (con, nul, com1, ...).
std::string file_stem(std::string_view name);

// "1A2B-3C4D": the code racers compare, over the race settings in force and `content` (the mods,
// the randomizer and the version).
std::string race_code(const nlohmann::json& settings, std::string_view content);

} // namespace mppm::presets
