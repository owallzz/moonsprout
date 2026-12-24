#pragma once
// Left click throws, host side (input.clickThrow; design in port/include/p2_click_throw.h).

union SDL_Event;

namespace mppm::click_throw {

// Every SDL event, from mppm::launcher::handle_event, after menu_mouse::before_events noted who has
// the mouse.
void handle_event(const SDL_Event& event);

} // namespace mppm::click_throw
