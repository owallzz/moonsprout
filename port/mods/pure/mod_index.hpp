#pragma once
// The list of mods the mod browser shows (docs/mods/INDEX.md): parsing, checks and versions.
// Pure: no Aurora, SDL, p2_net or network.
//
// The list is untrusted. An entry that breaks a rule is left out with a reason and the others stay,
// so one bad entry never hides the rest. Texts are cleaned of control characters here; they still
// need escaping before they go into RML.

#include "p2_mods.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::mods::pure {

constexpr size_t kIndexMaxBytes = 2 * 1024 * 1024;
constexpr size_t kIndexMaxMods  = 2000;
constexpr uint64_t kPackageMaxBytes = 256ull << 20; // a mod's zip; its unpacked files have kMaxModBytes

struct IndexMod {
	std::string id;
	std::string name; // the id when missing
	std::string version;
	std::string author;
	std::string description;
	std::string minMppm;  // ">=0.1", or "" for any
	bool compatible = true; // this build is new enough for minMppm
	bool cosmetic   = false;
	std::string homepage; // https, or ""
	std::string download; // the zip's address
	uint64_t size = 0;    // of the zip
	Hash sha256{};        // of the zip
};

struct ModIndex {
	bool ok = false;
	std::string error; // one sentence when !ok
	std::vector<IndexMod> mods;        // sorted by name, then id
	std::vector<std::string> skipped;  // "<id or position>: <why>." for each entry left out
};

// `local`: the list came from a file on this computer (a mod author's test), so "download" may also be
// a file path, relative to the list. Otherwise only https is accepted. Never throws.
ModIndex parse_index(std::string_view json, std::string_view buildVersion, bool local);

// Semantic versioning precedence: -1, 0 or 1. Build metadata is ignored. Both must be valid_semver.
int compare_semver(std::string_view a, std::string_view b);

// An https address without spaces, control characters, quotes or a user name in it.
bool is_https_url(std::string_view url);

struct ModUpdate {
	std::string id;
	std::string name;
	std::string from;
	std::string to;
};
// The installed mods with a newer, compatible version in the list.
std::vector<ModUpdate> find_updates(const std::vector<ModInfo>& installed, const ModIndex& index);

} // namespace mppm::mods::pure
