#pragma once
// Installing an update from inside Moonsprout (docs/launcher/UPDATES.md): download, check the
// SHA-256, unpack beside the program, and swap at the next start with a rollback when the new version
// does not come up. update_check.hpp finds the release, update_core.hpp moves the files, and
// update_window.hpp is the UI. Settings, saves and mods are never touched.
//
// Main thread only. Nothing is downloaded until the player asks for it.
//
// Test hooks (raw environment, like MPPM_UPDATE_MOCK):
//   MPPM_UPDATE_PACKAGE=<file>, MPPM_UPDATE_DIGEST=sha256:<hex>  use this file instead of the
//       download (the check of the digest stays), and allow it in a development build.
//   MPPM_UPDATE_TEST=install  install an available update and restart without any input.

#include <cstdint>
#include <string>

namespace mppm::launcher::self_update {

// First thing in main(): finishes or rolls back an update. May not return: the process that swapped
// the files starts the new version, watches it come up, and leaves (it returns when the new version
// failed and the old one, this process, carries on). Costs one file lookup when there is nothing to do.
void on_process_start();

// Whether this copy can install updates itself. When not, `reason` is a sentence for the player.
struct Availability {
    bool possible = false;
    std::string reason;
};
// Looks at the files of this copy and tests that its folder can be written to.
Availability availability();

enum class Phase { Idle, Downloading, Preparing, Ready, Failed, Canceled };
struct Status {
    Phase phase = Phase::Idle;
    uint64_t done = 0;
    uint64_t total = 0;  // 0 when unknown
    std::string version; // being installed
    std::string message; // Failed: what went wrong, for the player
};

// Downloads and prepares the release update_check found. No-op while one is running or ready.
void begin();
void cancel();
Status poll();
// Forgets a finished (failed or canceled) attempt.
void reset();

// Phase::Ready: restarts into the start menu, which swaps the files on the way. Does not return.
void restart_and_install();

// Once per frame, from launcher::update: confirms a freshly installed version once it runs.
void frame();

// Why the last update was undone, once; "" when it was not.
std::string take_failure();

} // namespace mppm::launcher::self_update
