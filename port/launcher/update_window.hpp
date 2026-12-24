#pragma once
// The update dialogs (docs/launcher/UPDATES.md): the offer with Update Now, the progress, and the
// restart. Opened by the start menu's update pill and by Settings > Interface > Updates.

namespace mppm::ui {

// Pushes the dialog that fits the state: the offer, the running download, or "ready to install".
void open_update_window();

// Shows why the last update was undone, if it was. True when a dialog was pushed.
bool show_update_failure_if_any();

} // namespace mppm::ui
