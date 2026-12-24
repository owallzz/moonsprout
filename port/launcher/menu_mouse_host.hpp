#pragma once
// Mouse in the game's own menus, host side (port/include/p2_menu_mouse.h).

union SDL_Event;

namespace mppm::menu_mouse {

// From mppm::launcher::before_events, before each poll: notes whether a launcher window is up and
// the window has focus, which the UI may change while it handles the batch before handle_event.
void before_events();

// Every SDL event, from mppm::launcher::handle_event: counts the game's clicks and wheel notches.
void handle_event(const SDL_Event& event);

// The mouse button event being handled is the game's: no launcher window was up before it and the
// game window already had focus.
bool click_is_for_game();

// Right now: the game window has focus and no launcher window is open.
bool game_has_focus();

// The keyboard layout of `port` binds `key` (a scancode or PAD_KEY_MOUSE_*).
bool key_bound(int port, int key);

} // namespace mppm::menu_mouse
