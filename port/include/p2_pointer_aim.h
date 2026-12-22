// Mouse pointer aim (input.pointerAim, docs/launcher/SETTINGS.md 4; PORT_PLAN.md M4 "Default
// keyboard/mouse layout"). With it on, the throw cursor sits on the ground under the mouse instead
// of being steered by the stick, like the pointer controls of the Wii release.
//
// The aim travels as pad state so replays see it like any other input (PORT_PLAN.md
// "Input and camera additions"; online play keeps Classic aim until its 8-byte wire input carries
// these two bytes): before the netplay exchange, the mouse player's port
// gets the cursor's offset from its captain packed into PADStatus.analogA / analogB, two bytes no
// controller fills on PC (Aurora's PADRead leaves them 0) and the game never reads:
//
//   analogB = 0        no pointer this frame: Classic stick aim, exactly as before
//   analogB = 1..255   cursor distance from the captain, 0..max cursor radius (NaviParms p046)
//   analogA = 0..255   cursor direction, a full turn in 256 steps, angle 0 = +Z, as atan2(x, z)
//
// Only the encode (local, port/game/pointer_aim.cpp) depends on the setting. The decode in
// Navi::makeVelocity runs for every captain whatever the local setting says, so peers stay in step
// when only one of them aims with the mouse.
#pragma once

#ifdef __cplusplus
#include <cmath>
#include <cstdint>

namespace p2pointer {

constexpr float kTwoPi = 6.28318530717958647692f;

struct Packed {
    uint8_t angle;  // analogA
    uint8_t radius; // analogB; 0 = no pointer
};

// The offset (dx, dz) from the captain to the point under the mouse, clamped to maxRadius.
inline Packed pack(float dx, float dz, float maxRadius)
{
    if (!(maxRadius > 0.0f)) {
        return {0, 0};
    }
    float r = std::sqrt(dx * dx + dz * dz);
    if (!(r == r)) { // NaN
        return {0, 0};
    }
    if (r > maxRadius) {
        r = maxRadius;
    }
    float a = std::atan2(dx, dz); // -pi..pi
    if (a < 0.0f) {
        a += kTwoPi;
    }
    const int steps  = static_cast<int>(a / kTwoPi * 256.0f + 0.5f) & 0xFF; // a >= 0: +0.5 rounds (no lroundf: p2libm_check)
    const int radius = 1 + static_cast<int>(r / maxRadius * 254.0f + 0.5f);
    return {static_cast<uint8_t>(steps), static_cast<uint8_t>(radius > 255 ? 255 : radius)};
}

inline bool active(uint8_t radiusByte) { return radiusByte != 0; }

// The angle in radians (0..2pi) and the distance (0..maxRadius) a packed pair stands for. The
// caller turns the angle into x = sin, z = cos with the game's own trig, so every peer gets the
// same floats.
inline float unpack_angle(uint8_t angleByte) { return static_cast<float>(angleByte) * (kTwoPi / 256.0f); }
inline float unpack_radius(uint8_t radiusByte, float maxRadius)
{
    return radiusByte == 0 ? 0.0f : static_cast<float>(radiusByte - 1) * (maxRadius / 254.0f);
}

// Where a point given as a fraction of the window falls inside the game's picture. Aurora fits the
// content frame buffer (contentW x contentH) into the window, centred, keeping its shape
// (webgpu::calculate_present_viewport). Returns false outside the picture (the bars).
inline bool window_to_content(float wx, float wy, float windowW, float windowH, float contentW, float contentH,
                              float& fx, float& fy)
{
    if (!(windowW > 0.0f && windowH > 0.0f && contentW > 0.0f && contentH > 0.0f)) {
        return false;
    }
    float vw = windowW;
    float vh = windowW * contentH / contentW;
    if (vh > windowH) {
        vh = windowH;
        vw = windowH * contentW / contentH;
    }
    const float left = (windowW - vw) * 0.5f;
    const float top  = (windowH - vh) * 0.5f;
    fx               = (wx - left) / vw;
    fy               = (wy - top) / vh;
    return fx >= 0.0f && fx < 1.0f && fy >= 0.0f && fy < 1.0f;
}

// A ray from the camera through a point of the picture. `view` is the camera's 3x4 view matrix
// (world to view, rows = the camera's right, up and back axes), fovyDeg and aspect its projection
// (C_MTXPerspective). ndcX, ndcY: -1..1, +Y up. Writes the eye and the direction in world space.
inline void picture_ray(const float view[3][4], float fovyDeg, float aspect, float ndcX, float ndcY, float eye[3],
                        float dir[3])
{
    const float t = std::tan(fovyDeg * 0.5f * (kTwoPi / 360.0f));
    const float v[3] = {ndcX * t * aspect, ndcY * t, -1.0f}; // view space, looking down -Z
    for (int i = 0; i < 3; ++i) {
        // world = R^T * v; eye = -R^T * translation
        dir[i] = view[0][i] * v[0] + view[1][i] * v[1] + view[2][i] * v[2];
        eye[i] = -(view[0][i] * view[0][3] + view[1][i] * view[1][3] + view[2][i] * view[2][3]);
    }
}

// Where that ray meets the level plane y = groundY. False when it runs level or upward.
inline bool ray_ground(const float eye[3], const float dir[3], float groundY, float& x, float& z)
{
    if (!(dir[1] < -1.0e-4f)) {
        return false;
    }
    const float k = (groundY - eye[1]) / dir[1];
    if (!(k > 0.0f)) {
        return false;
    }
    x = eye[0] + dir[0] * k;
    z = eye[2] + dir[2] * k;
    return true;
}

// The other way round: where a point of the world shows up in the picture. False behind the camera.
inline bool project(const float view[3][4], float fovyDeg, float aspect, const float point[3], float& ndcX, float& ndcY)
{
    float v[3];
    for (int i = 0; i < 3; ++i) {
        v[i] = view[i][0] * point[0] + view[i][1] * point[1] + view[i][2] * point[2] + view[i][3];
    }
    const float t = std::tan(fovyDeg * 0.5f * (kTwoPi / 360.0f));
    if (!(v[2] < -1.0f) || !(t > 0.0f && aspect > 0.0f)) {
        return false;
    }
    ndcX = v[0] / (-v[2] * t * aspect);
    ndcY = v[1] / (-v[2] * t);
    return true;
}

} // namespace p2pointer
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct PADStatus;

// Host side, port/launcher/pointer_aim_host.cpp. 1 when pointer aim should drive the cursor this
// frame: the setting is on, the window has focus, no launcher window is open, and the mouse has
// moved inside the game's picture since the window got focus. *fx, *fy: the mouse as a fraction of
// the picture (0..1, +Y down). *port: the mouse player's pad port (the first keyboard port, else 0).
int p2_host_pointer_aim(float* fx, float* fy, int* port);

// Game side, port/game/pointer_aim.cpp. JUTGamePad::read, after the Menu Buttons remap and before
// the netplay exchange: packs the mouse player's cursor into analogA / analogB while a captain of
// theirs is in play, and does the same for each player with gyro aim (p2_gyro_aim.h). Leaves every
// port alone otherwise.
void p2_game_pointer_aim(struct PADStatus* status);

#ifdef __cplusplus
}
#endif
