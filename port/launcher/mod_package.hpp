#pragma once
// Putting a downloaded mod into the mods folder (docs/mods/INDEX.md): checks the zip against the list,
// unpacks only what the mod's own mod.json names, checks the result like any other mod, and swaps it
// in. Host C++ only (no SDL, no UI, no network): tests/mod_browser_test.cpp runs it.
//
// The zip is untrusted. Its file names never choose where something is written: a file is taken only
// when mod.json lists it and the mod path rules (pure::entry_key) allow it.
//
// Folders it uses inside the mods folder (names with a dot are never mods):
//   .download/<id>.zip    the download
//   .staging/<id>/        the unpacked mod, until it passed every check
//   .previous/<id>/       the version an update replaced, kept so own changes are not lost

#include "../mods/pure/mod_index.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::launcher::mod_package {

std::filesystem::path download_path(const std::filesystem::path& modsDir, const std::string& id);

// The mods in the folder with the id, name and version their mod.json gives (no file is hashed or
// checked, unlike mods::scan). A mod.json that can't be read leaves the version empty.
std::vector<mods::ModInfo> installed(const std::filesystem::path& modsDir);

struct Result {
    bool ok = false;
    bool canceled = false;
    std::string error; // a sentence for the player
};

// Installs or replaces the mod `want` from download_path(). The mod's place and state in
// load_order.txt stay as they are; a new mod is not turned on. The download is deleted either way.
// `keepGoing` returns false to cancel; nothing has changed then.
Result install(const std::filesystem::path& modsDir, const mods::pure::IndexMod& want, std::string_view buildVersion,
    const std::function<bool()>& keepGoing);

} // namespace mppm::launcher::mod_package
