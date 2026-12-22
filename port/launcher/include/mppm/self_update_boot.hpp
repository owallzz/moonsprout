#pragma once
// The self-update's part of main() (port/launcher/self_update.hpp has the rest).

namespace mppm::launcher::self_update {

// First thing in main(): finishes or rolls back an update. May not return.
void on_process_start();

} // namespace mppm::launcher::self_update
