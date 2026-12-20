#pragma once
// Menu Confirm and Menu Back (docs/launcher/SETTINGS.md 4): which face buttons select and back
// out in menus, Moonsprout's and the game's own. Gameplay bindings are untouched; in a menu the
// GameCube buttons are reordered so the chosen buttons read as GameCube A and B.

#include <cstdint>

namespace mppm::launcher {

// `buttons` (PAD_BUTTON_* bits from `port`'s mapping) as the menus should see them: the bit the
// Menu Confirm button produces becomes PAD_BUTTON_A, the Menu Back one PAD_BUTTON_B, and the bits
// they displace move to the buttons that had A and B, so no button is lost. Unchanged when both
// settings resolve to the game's own A and B.
std::uint16_t remap_menu_buttons(unsigned port, std::uint16_t buttons);

} // namespace mppm::launcher
