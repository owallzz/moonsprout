// Pointer aim self-test: the pure half of port/include/p2_pointer_aim.h (packing the cursor into
// analogA / analogB, the window-to-picture mapping, and the camera ray). Exit status 0 on pass.
#include "p2_pointer_aim.h"

#include <cmath>
#include <cstdio>

namespace {

int sFailures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++sFailures;
    }
}

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

// C_MTXLookAt: rows = right, up, back (camera to eye), translation = -dot(axis, eye).
void look_at(const float eye[3], const float target[3], float m[3][4]) {
    float back[3] = {eye[0] - target[0], eye[1] - target[1], eye[2] - target[2]};
    float len     = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
    for (float& v : back) v /= len;
    const float up[3] = {0.0f, 1.0f, 0.0f};
    float right[3]    = {up[1] * back[2] - up[2] * back[1], up[2] * back[0] - up[0] * back[2], up[0] * back[1] - up[1] * back[0]};
    len               = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    for (float& v : right) v /= len;
    const float camUp[3] = {back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2],
                            back[0] * right[1] - back[1] * right[0]};
    const float* rows[3] = {right, camUp, back};
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) m[r][c] = rows[r][c];
        m[r][3] = -(rows[r][0] * eye[0] + rows[r][1] * eye[1] + rows[r][2] * eye[2]);
    }
}

// Project a world point the way GX does (view matrix, then perspective): NDC x, y.
void project(const float m[3][4], float fovy, float aspect, const float p[3], float& nx, float& ny) {
    float v[3];
    for (int r = 0; r < 3; ++r) v[r] = m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3];
    const float t = std::tan(fovy * 0.5f * 3.14159265f / 180.0f);
    nx            = (v[0] / -v[2]) / (t * aspect);
    ny            = (v[1] / -v[2]) / t;
}

} // namespace

int main() {
    const float maxR = 180.0f;

    // Round trip: every direction and distance comes back within one step.
    float worstAngle = 0.0f, worstRadius = 0.0f;
    for (int i = 0; i < 360; i += 7) {
        for (float r = 0.0f; r <= maxR; r += 13.0f) {
            const float a  = i * 3.14159265f / 180.0f;
            const float dx = r * std::sin(a), dz = r * std::cos(a);
            const auto p   = p2pointer::pack(dx, dz, maxR);
            check(p2pointer::active(p.radius), "packed pointer is active");
            const float ua = p2pointer::unpack_angle(p.angle);
            const float ur = p2pointer::unpack_radius(p.radius, maxR);
            const float bx = ur * std::sin(ua), bz = ur * std::cos(ua);
            const float err = std::sqrt((bx - dx) * (bx - dx) + (bz - dz) * (bz - dz));
            if (r > 0.0f) worstAngle = std::fmax(worstAngle, err);
            worstRadius = std::fmax(worstRadius, std::fabs(ur - r));
        }
    }
    check(worstRadius <= maxR / 254.0f * 0.51f, "radius within half a step");
    check(worstAngle <= maxR * (6.2832f / 256.0f) * 0.51f + maxR / 254.0f, "position within a step at max range");

    // Beyond the radius: clamped to the edge, same direction.
    {
        const auto p = p2pointer::pack(1000.0f, 0.0f, maxR); // +X
        check(p.radius == 255, "far point clamps to max radius");
        check(p.angle == 64, "+X is a quarter turn");
        check(p2pointer::pack(0.0f, -50.0f, maxR).angle == 128, "-Z is a half turn");
        check(p2pointer::pack(-50.0f, 0.0f, maxR).angle == 192, "-X is three quarters");
        check(p2pointer::pack(0.0f, 0.0f, maxR).radius == 1, "on the captain: radius byte 1, still active");
        check(!p2pointer::active(0), "0 means Classic aim");
        check(p2pointer::pack(1.0f, 1.0f, 0.0f).radius == 0, "bad max radius packs nothing");
        check(p2pointer::pack(NAN, 1.0f, maxR).radius == 0, "NaN packs nothing");
    }

    // Window to picture: a 4:3 picture pillarboxed in a 16:9 window.
    {
        float fx, fy;
        check(p2pointer::window_to_content(960.0f, 540.0f, 1920.0f, 1080.0f, 640.0f, 480.0f, fx, fy), "centre inside");
        check(near(fx, 0.5f, 1e-4f) && near(fy, 0.5f, 1e-4f), "centre maps to centre");
        check(!p2pointer::window_to_content(100.0f, 540.0f, 1920.0f, 1080.0f, 640.0f, 480.0f, fx, fy), "left bar is outside");
        check(p2pointer::window_to_content(240.0f, 0.0f, 1920.0f, 1080.0f, 640.0f, 480.0f, fx, fy) && near(fx, 0.0f, 1e-4f),
              "picture's left edge");
        // Letterbox: wide picture in a tall window.
        check(p2pointer::window_to_content(400.0f, 300.0f, 800.0f, 600.0f, 1600.0f, 600.0f, fx, fy) && near(fy, 0.5f, 1e-4f),
              "letterbox centre");
        check(!p2pointer::window_to_content(400.0f, 10.0f, 800.0f, 600.0f, 1600.0f, 600.0f, fx, fy), "top bar is outside");
    }

    // Camera ray: a point projected the GX way comes back under the pointer.
    {
        const float eye[3]    = {120.0f, 400.0f, -300.0f};
        const float target[3] = {100.0f, 0.0f, 50.0f};
        float view[3][4];
        look_at(eye, target, view);
        const float fovy = 30.0f, aspect = 1.357f * 1.3f;
        const float points[][3] = {{100.0f, 0.0f, 50.0f}, {160.0f, 0.0f, 20.0f}, {40.0f, 0.0f, 140.0f}, {90.0f, 0.0f, -60.0f}};
        for (const auto& p : points) {
            float nx, ny;
            project(view, fovy, aspect, p, nx, ny);
            float e[3], d[3], x, z;
            p2pointer::picture_ray(view, fovy, aspect, nx, ny, e, d);
            check(near(e[0], eye[0], 0.01f) && near(e[1], eye[1], 0.01f) && near(e[2], eye[2], 0.01f), "eye recovered");
            check(p2pointer::ray_ground(e, d, 0.0f, x, z), "ray hits the ground");
            check(near(x, p[0], 0.05f) && near(z, p[2], 0.05f), "ground point recovered");
        }
        // Screen right is the camera's right: looking down +Z from behind, right is -X.
        float e[3], d[3], xr, zr, xl, zl;
        const float eye2[3] = {0.0f, 300.0f, -300.0f}, tgt2[3] = {0.0f, 0.0f, 0.0f};
        look_at(eye2, tgt2, view);
        p2pointer::picture_ray(view, fovy, aspect, 0.5f, 0.0f, e, d);
        p2pointer::ray_ground(e, d, 0.0f, xr, zr);
        p2pointer::picture_ray(view, fovy, aspect, -0.5f, 0.0f, e, d);
        p2pointer::ray_ground(e, d, 0.0f, xl, zl);
        check(xr < 0.0f && xl > 0.0f, "screen right is camera right");
        // Above the horizon: no ground.
        p2pointer::picture_ray(view, 170.0f, aspect, 0.0f, 1.0f, e, d);
        check(!p2pointer::ray_ground(e, d, 0.0f, xr, zr), "sky has no ground");
    }

    if (sFailures == 0) {
        std::printf("pointer_aim_test: all passed\n");
        return 0;
    }
    std::printf("pointer_aim_test: %d failed\n", sFailures);
    return 1;
}
