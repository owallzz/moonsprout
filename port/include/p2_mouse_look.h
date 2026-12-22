// Mouse Look (input.mouseLook, docs/launcher/SETTINGS.md 4): the mouse turns and tilts the camera as
// well as placing the throw cursor. Three ways to share the one mouse, chosen by the player:
//
//   hold     the mouse aims (Pointer Aim); while the look button is held it turns the camera instead
//   direct   the mouse is captured: left / right turns the camera, the cursor stays ahead of the
//            captain; up / down moves it nearer or farther, then tilts the camera
//   push     the mouse is captured: the cursor moves freely around the captain, as far as he can
//            throw, and pushing it past that turns or tilts the camera
//
// The aim travels in analogA / analogB (p2_pointer_aim.h). The look travels in the same pad state, so
// a replay reads it back like any other input: on a tick where the mouse turned the camera, kFlag (a
// button bit no controller has) is set and the two analog trigger bytes carry the turn and the tilt
// instead of the triggers. Only that tick: JUTGamePad reads the triggers as released then. The
// digital L and R are button bits and are not touched. PlayCamera::updateFreeCamera decodes it.
// Offline only for now, like Pointer Aim.
#pragma once

#ifdef __cplusplus
#include <cstdint>

namespace p2look {

constexpr uint16_t kFlag     = 0x2000; // PADStatus.button: triggerLeft / triggerRight hold turn / tilt
constexpr float kStep        = 0.003f; // rad for one unit of a byte
constexpr int kMaxUnits      = 127;    // so at most 0.38 rad a tick, 650 degrees a second
constexpr float kRadPerPixel = 0.0022f; // at 100% speed

enum class Mode : int { Off = 0, Hold = 1, Direct = 2, Push = 3 };

// Where the cursor may go in the captured modes: on the ground, from the captain, as the camera sees it
// (+X right, +Y toward the camera, like the mouse), in units of the cursor's full reach. Not a point of
// the picture, so it means the same at every tilt and zoom.
struct Box {
    float x0, y0, x1, y1;
};
constexpr Box kDirectBox = {0.0f, -1.0f, 0.0f, -0.3f};
constexpr Box kPushBox   = {-0.95f, -1.0f, 0.95f, 0.7f};
constexpr float kStartX  = 0.0f;
constexpr float kStartY  = -0.7f;
// How far the mouse moves to cover the reach, as a fraction of the picture's height.
constexpr float kReachOfHeight = 0.25f;

struct Aim {
    float x, y;
};

inline float push_axis(float& v, float d, float lo, float hi)
{
    const float want = v + d;
    v                = want < lo ? lo : want > hi ? hi : want;
    return want - v; // what did not fit
}

// Moves the cursor by (dx, dy); what the box does not take is left in over, for the camera.
inline Aim move(Aim& aim, const Box& box, float dx, float dy)
{
    Aim over;
    over.x = push_axis(aim.x, dx, box.x0, box.x1);
    over.y = push_axis(aim.y, dy, box.y0, box.y1);
    return over;
}

// Motion waiting to be sent, in radians: turn to the right, tilt up (the view, not the camera).
struct Pending {
    float turn;
    float tilt;
};

inline int take_axis(float& pending)
{
    if (!(pending == pending)) { // NaN
        pending = 0.0f;
    }
    float units = pending / kStep;
    if (units > kMaxUnits) {
        units = kMaxUnits;
    } else if (units < -kMaxUnits) {
        units = -kMaxUnits;
    }
    const int q = static_cast<int>(units < 0.0f ? units - 0.5f : units + 0.5f);
    pending -= static_cast<float>(q) * kStep;
    if (pending > kStep || pending < -kStep) {
        pending = 0.0f; // faster than a tick can carry: drop it rather than keep turning afterwards
    }
    return q;
}

struct Packed {
    bool any;
    uint8_t turn; // triggerLeft
    uint8_t tilt; // triggerRight
};

// Takes this tick's part of the motion; fractions of a unit stay pending, so slow moves add up.
inline Packed take(Pending& pending)
{
    const int turn = take_axis(pending.turn);
    const int tilt = take_axis(pending.tilt);
    return {turn != 0 || tilt != 0, static_cast<uint8_t>(turn + 128), static_cast<uint8_t>(tilt + 128)};
}

inline float unpack(uint8_t byte) { return static_cast<float>(static_cast<int>(byte) - 128) * kStep; }

} // namespace p2look

extern "C" {
#endif

typedef struct P2MouseLook {
    int port;           // the mouse player's pad port
    int aim;            // 1: put the throw cursor at fx, fy
    int relative;       // 1: fx, fy are an offset from the captain (Box above); 0: a point of the picture
    float fx, fy;
    int look;           // 1: turn and tilt hold this tick's camera motion (p2look::unpack)
    unsigned char turn, tilt;
} P2MouseLook;

// Host side, port/launcher/mouse_look_host.cpp, once per pad read. field: 1 while the captains are in
// play and the mouse may be used; 0 lets the pointer go. recentre: 1 on a press of L. Returns 0 when
// Mouse Look is off (Pointer Aim then works as before).
int p2_host_mouse_look(int field, int recentre, P2MouseLook* out);

#ifdef __cplusplus
}
#endif
