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
//   .staging/.swap        there while an installed version is being replaced (recover)
//   .staging/.older       what .previous/<id> held before, until the swap is done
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
    bool replaced = false; // there was a folder already; it is in .previous now
    std::string error;     // sentences for the player
};

// Installing has two steps, so that the slow one can run on a worker and the one that changes the
// player's mods can't overlap with a game that starts or a program that quits.
//
// prepare() checks and unpacks download_path() into .staging. `keepGoing` returns false to cancel. The
// download is deleted either way, and on failure .staging too. The installed mods are not touched.
Result prepare(const std::filesystem::path& modsDir, const mods::pure::IndexMod& want, std::string_view buildVersion,
    const std::function<bool()>& keepGoing);

// commit() puts the prepared mod in place with a few renames. It does not wait: Busy means that a file is in
// use and nothing has changed, so the caller tries again or calls discard(). Failed also has the reason
// in `result.error`. A mod that wasn't there before is switched off if load_order.txt still had it on.
enum class Commit { Done, Busy, Failed };
Commit commit(const std::filesystem::path& modsDir, const std::string& id, Result& result);
void discard(const std::filesystem::path& modsDir); // drops .staging

// Repairs a commit() that was stopped halfway (crash, power loss). Call before the mods are read.
void recover(const std::filesystem::path& modsDir);
// The mod's folder is a link (an author's own setup). It is never replaced.
bool linked(const std::filesystem::path& modsDir, const std::string& id);

// Both steps, trying for about two seconds.
Result install(const std::filesystem::path& modsDir, const mods::pure::IndexMod& want, std::string_view buildVersion,
    const std::function<bool()>& keepGoing);

} // namespace mppm::launcher::mod_package
