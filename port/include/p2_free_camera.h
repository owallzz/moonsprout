// Free camera (game.freeCamera, docs/launcher/SETTINGS.md 6; PORT_PLAN.md M4 "Input and camera
// additions"): the C-stick turns and tilts the camera smoothly instead of steering the Pikmin group.
//
//   C-stick                 turn (left / right) and tilt (up / down)
//   R held + C-stick up/down  zoom smoothly; a tap of R still steps through the three zoom levels
//   Z held + C-stick        steer the group, as the C-stick does without this setting
//   L                       behind the captain, as before, with the tilt back to the zoom level's own
//
// The camera is stepped inside the game tick and the control stick is relative to it, so this is part
// of the simulation: the setting is Net::Synced and everything here is a function of the exchanged pad
// state and the tick, with plain arithmetic only (no libm). Used by PlayCamera (src/
// plugProjectNishimuraU/playCamera.cpp) and Navi::makeCStick, both behind gP2Config.freeCamera.
#pragma once

#ifdef __cplusplus

namespace p2freecam {

constexpr float kDeadZone  = 0.15f; // of the stick's travel
constexpr float kTurnSpeed = 2.4f;  // rad/s at full tilt
constexpr float kTiltSpeed = 1.2f;  // rad/s
constexpr float kZoomSpeed = 1.2f;  // zoom factor a second
constexpr float kMinPitch  = 0.10f; // rad above the horizon, about 6 degrees
constexpr float kMaxPitch  = 1.40f; // about 80 degrees: never straight down, where "up" flips
constexpr float kMinZoom   = 0.5f;  // times the zoom level's own distance
constexpr float kMaxZoom   = 1.6f;

struct State {
    float pitch; // rad above the captain's horizon
    float zoom;  // factor on the zoom level's distance
};

inline float clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// The stick with its dead zone taken out: 0 inside it, then smoothly up to -1..1, gentle at first.
inline float shape(float v)
{
    const float m = v < 0.0f ? -v : v;
    if (!(m > kDeadZone)) {
        return 0.0f;
    }
    float t = (m - kDeadZone) / (1.0f - kDeadZone);
    if (t > 1.0f) {
        t = 1.0f;
    }
    t = t * (0.4f + 0.6f * t);
    return v < 0.0f ? -t : t;
}

// Where the C-stick goes this tick. Z held gives it back to the group.
inline bool steers_camera(bool enabled, bool heldZ) { return enabled && !heldZ; }

// One tick. x, y: the C-stick (-1..1, right and up positive). Returns how far the view turns to the
// right, in radians; tilts or zooms `state`.
inline float step(State& state, float x, float y, bool heldR, float dt)
{
    const float up = shape(y);
    if (heldR) {
        state.zoom = clamp(state.zoom - up * kZoomSpeed * dt, kMinZoom, kMaxZoom); // up: closer
    } else {
        state.pitch = clamp(state.pitch - up * kTiltSpeed * dt, kMinPitch, kMaxPitch); // up: look up
    }
    return shape(x) * kTurnSpeed * dt;
}

} // namespace p2freecam

#endif
