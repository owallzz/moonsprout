#pragma once
// Presets and the race lockout (docs/launcher/PRESETS.md). The file format is preset_core.hpp; this
// is the part that knows the settings: which ones a preset carries (settings_shareable), what using
// one would change, the player's own presets in <user data>/presets/, and the race.
//
// Main thread only. The window is presets_window.hpp.

#include "preset_core.hpp"
#include "settings.hpp"

#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::presets {

struct Result {
    std::string error; // one sentence for the player; empty = it worked
    explicit operator bool() const { return error.empty(); }
};

// ---- Settings to presets and back ----

// The settings as the player chose them (not what the command line, a lock or an online game
// makes of them), every shareable one, defaults included, so the file means the same everywhere.
Preset capture(std::string_view name);

// The groups a player can take or leave, named after the Settings tabs.
struct Change {
    const Meta* meta = nullptr;
    nlohmann::json value; // normalized
};
struct Section {
    std::string title;
    std::vector<Change> changes; // only the settings that would become different
};
// What using a preset would do here. Unknown keys and keys presets never carry are only counted.
struct Review {
    std::vector<Section> sections; // the ones the preset has settings for
    int changes     = 0;
    int unknown     = 0; // not a setting of this version
    int notShared   = 0; // a setting presets don't carry: ignored whatever the file says
    int invalid     = 0; // a value this setting can't take
    int missing     = 0; // shareable settings the file doesn't have (an older version wrote it)
    bool cheats     = false; // turns a cheat on, or keeps one on
    bool raceBroken = false; // a race setting is among `invalid`
};
Review review(const Preset& preset);
// Sets the changes of the sections not in `skip`, as choices in Settings. Returns how many.
int apply(const Review& review, const std::set<std::string>& skip);

// ---- The player's presets ----

struct Entry {
    std::string file; // the file name in the presets folder: its id
    Preset preset;
};
struct Library {
    std::vector<Entry> entries; // by name
    int unreadable = 0;
};
Library list();
std::string folder_utf8();
std::string path_utf8(const std::string& file);
// Adds a preset under a new file name; a name already in use gets a number. `file`: its id.
Result add(Preset preset, std::string* file = nullptr);
// Keeps the settings as they are now in one entry of their own ("Before the last preset"), so
// using a preset can be undone.
Result keep_previous();
Result remove(const std::string& file);
// Reads a preset from a borealis::io location (a picked or dropped file) and adds it.
Result import_from(const std::string& location, std::string* file = nullptr);

// ---- The race ----
//
// A race is a preset whose race settings (settings_race_relevant) are locked for as long as it is
// on. It is kept in <user data>/race.json, so it lasts through restarts until the player ends it.
// The window only starts and ends one on the start menu, so the settings can't change during a run.

// launcher::preinit, after the command line and environment: puts a race that was on back.
void race_boot();
// The race that is on, or nullptr.
const Preset* race();
// Why this preset can't be raced, or "".
std::string race_problem(const Preset& preset);
Result race_start(const Preset& preset);
Result race_end();
// The code of the race in force with this content (the version, the mods and the permalink).
std::string current_race_code(std::string_view content);
// The code of the running game; presets_window.cpp (it asks the mods and the randomizer).
std::string running_race_code();

} // namespace mppm::presets
