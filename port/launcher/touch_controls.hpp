#pragma once
// Touch controls over the game (input.touchControls, docs/launcher/SETTINGS.md 4): an on-screen
// GameCube pad for Player 1, for phones and tablets without a controller. The fingers feed Aurora's
// virtual pad, so the presses go through JUTGamePad::read like a controller's (Menu Buttons, the
// online exchange). They show after a touch and step aside for a controller, keyboard or mouse,
// and while a launcher menu is open. Layout and finger tracking: touch_layout.hpp.

union SDL_Event;

namespace mppm::touch {

// Adds the (passive) document that draws the controls. After ui::initialize.
void install();

// Every SDL event, before the launcher's other handlers. True: the event belongs to a control, and
// nothing else may act on it.
bool handle_event(const SDL_Event& event);

// Once per presented frame.
void update();

// Once per game pad read, after it (p2_host_menu_pad): `menu` as p2_game_pad_menu_layout tells it.
void after_pad_read(bool menu);

// Touch is what Player 1 plays with right now.
bool active();

// The mouse pointer is where a finger on a control put it (SDL moves the mouse with the first
// finger), so it points at nothing.
bool owns_pointer();

} // namespace mppm::touch
