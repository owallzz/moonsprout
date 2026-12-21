#pragma once
// Mouse in the game's own menus, host side (port/include/p2_menu_mouse.h).

union SDL_Event;

namespace mppm::menu_mouse {

// Every SDL event, from mppm::launcher::handle_event: counts the game's clicks and wheel notches.
void handle_event(const SDL_Event& event);

} // namespace mppm::menu_mouse
