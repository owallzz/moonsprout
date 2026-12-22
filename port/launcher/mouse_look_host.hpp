#pragma once
// Mouse Look, host side (port/include/p2_mouse_look.h).

namespace mppm::mouse_look {

// From mppm::launcher::before_events, before each poll: gives the pointer back when a launcher window
// is up, the window lost focus, or the game stopped reading its pads (a load).
void before_events();

} // namespace mppm::mouse_look
