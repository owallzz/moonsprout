#pragma once
// The mod browser's list, its update check and the install in progress (docs/mods/INDEX.md). The
// window is mod_browser_window.cpp. Everything here is called on the main thread; the network, the
// file checks and the unpacking run on borealis' worker pool.
//
// The list comes from mods.indexUrl: an https address, or a file on this computer (for a mod
// author's tests). Opening the browser fetches it. Without the browser it is fetched once per start,
// at the start menu, only when a mod is installed and the player agreed to update checks.

#include "../mods/pure/mod_index.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace mppm::launcher::mod_browser {

enum class ListState { Idle, Loading, Ready, Failed };

// Fetches the list again (no-op while a fetch runs).
void refresh();
// Once per process at the start menu: the automatic update check, if the settings allow it.
void begin_update_check();
// Collects finished work. Cheap; called every frame by the launcher.
void frame();
// Stops a download that is larger than the list says. Called whenever events are read, so also while the
// window is minimized and there are no frames.
void watch_download();
// Once at startup, before the mods are read: puts right an update that was interrupted.
void recover();

ListState list_state();
// The last good list (it stays while a new one loads or after a failed refresh).
const mods::pure::ModIndex& list();
const std::string& list_error(); // a sentence, when Failed
const std::vector<mods::ModInfo>& installed();
const std::vector<mods::pure::ModUpdate>& updates();
// Changes whenever anything above does.
unsigned generation();
// Changes whenever a mod was installed or updated (the Mods window reads its folder again).
unsigned installs();

enum class Phase { Idle, Downloading, Installing, Done, Failed, Canceled };
struct Status {
    Phase phase = Phase::Idle;
    std::string id;
    std::string name;
    std::string version;
    bool update = false; // it replaces an installed version
    uint64_t done  = 0;
    uint64_t total = 0;
    std::string message; // Failed: sentences
};

// Why nothing can be installed now, or "".
std::string locked_reason();
// Starts downloading a mod of list(). False when it can't start (locked, or one is running).
bool install(const std::string& id);
void cancel();
const Status& status();
void reset(); // back to Idle after Done, Failed or Canceled

} // namespace mppm::launcher::mod_browser
