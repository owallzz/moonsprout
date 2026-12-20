#pragma once
// Settings > Video > Quality > "Get HD Texture Pack": the chooser (1080p / 4K / a .zip the player
// already has, with the author's credit and links) and the progress dialog of the install
// (texture_pack_install.hpp).

namespace mppm::ui {

// Pushes the chooser, or the progress dialog when an install is already running.
void open_texture_pack_window();

} // namespace mppm::ui
