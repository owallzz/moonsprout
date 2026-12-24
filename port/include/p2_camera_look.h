// Camera motion by hand (a thumb dragged over the free right side of the screen, port/launcher/
// touch_controls.cpp): how far the view turns this tick, carried in the pad state, so replays and
// online games see it like any other input.
//
// On a tick where the hand turned the camera, kFlag (a button bit no controller has) is set and the
// analog trigger bytes hold the turn (left) and a tilt (right, kept at 0 for now) instead of the
// triggers. JUTGamePad reads the analog triggers as released on that tick; the digital L and R are
// button bits and stay. The encode is local (p2_game_pad_menu_layout, after PADClamp and before the
// netplay exchange); the decode (PlayCamera::turnByHand) runs for every captain on every peer.
#pragma once

#ifdef __cplusplus
#include <cstdint>

namespace p2look {

constexpr uint16_t kFlag = 0x2000; // PADStatus.button
constexpr float kStep    = 0.003f; // rad for one unit of a byte
constexpr int kMaxUnits  = 127;    // so at most 0.38 rad a tick

inline uint8_t pack(int units) { return static_cast<uint8_t>(units + 128); }
inline float unpack(uint8_t byte) { return static_cast<float>(static_cast<int>(byte) - 128) * kStep; }

// Takes one tick's units out of `pending` (rad). What is less than a unit waits, so slow moves add
// up. A flick faster than a tick can carry goes on for one more tick at most.
inline int take(float& pending)
{
    constexpr float kMax = static_cast<float>(kMaxUnits) * kStep;
    if (!(pending == pending)) { // NaN
        pending = 0.0f;
    }
    if (pending > 2.0f * kMax) {
        pending = 2.0f * kMax;
    } else if (pending < -2.0f * kMax) {
        pending = -2.0f * kMax;
    }
    int units = static_cast<int>(pending / kStep); // toward zero
    units     = units > kMaxUnits ? kMaxUnits : units < -kMaxUnits ? -kMaxUnits : units;
    pending -= static_cast<float>(units) * kStep;
    return units;
}

} // namespace p2look

extern "C" {
#endif

// Host side (touch_controls.cpp), once per pad read while the captains are in play: how far Player 1's
// thumb turned the view to the right since the last one, in units of p2look::kStep.
int p2_host_camera_look(void);

#ifdef __cplusplus
}
#endif
