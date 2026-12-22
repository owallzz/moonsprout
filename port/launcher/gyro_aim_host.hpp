#pragma once
// Gyro aiming, host side (input.gyroAim; design in port/include/p2_gyro_aim.h).

union SDL_Event;

namespace mppm::gyro_aim {

// Every SDL event, from mppm::launcher::handle_event: adds up each controller's gyro samples.
void handle_event(const SDL_Event& event);

} // namespace mppm::gyro_aim
