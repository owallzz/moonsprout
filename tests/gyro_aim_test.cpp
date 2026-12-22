// Gyro aim self-test: port/include/p2_gyro_aim.h (drift, the pointer, mouse or gyro), the projection
// it uses from p2_pointer_aim.h, and SDL's sensor events from a virtual controller, so the event
// path is exercised without hardware. Exit status 0 on pass.
#define SDL_MAIN_HANDLED
#include "p2_gyro_aim.h"
#include "p2_pointer_aim.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

namespace {

int sFailures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++sFailures;
    }
}

bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

constexpr float kDt = 1.0f / 250.0f;

void test_integrator()
{
    float right = 0.0f, up = 0.0f;
    {
        p2gyro::Integrator m;
        for (int i = 0; i < 125; ++i) m.add(0.0f, -1.0f - 0.1f * (i & 1), kDt); // half a second to the right
        m.take(right, up);
        check(near(right, 0.525f, 0.01f) && near(up, 0.0f, 1.0e-4f), "negative yaw is a turn to the right");
        m.take(right, up);
        check(right == 0.0f && up == 0.0f, "take empties the motion");
        for (int i = 0; i < 125; ++i) m.add(1.0f + 0.1f * (i & 1), 0.0f, kDt);
        m.take(right, up);
        check(near(up, 0.525f, 0.01f) && near(right, 0.0f, 1.0e-4f), "positive pitch is up");
    }
    {
        p2gyro::Integrator m; // at rest, with a sensor that drifts
        for (int i = 0; i < 500; ++i) m.add(0.03f, -0.05f, kDt);
        m.take(right, up);
        check(near(m.bias_pitch(), 0.03f, 0.001f) && near(m.bias_yaw(), -0.05f, 0.001f), "learns the drift of a still controller");
        for (int i = 0; i < 2500; ++i) m.add(0.03f, -0.05f, kDt);
        m.take(right, up);
        check(near(right, 0.0f, 0.001f) && near(up, 0.0f, 0.001f), "ten seconds at rest move nothing");
    }
    {
        p2gyro::Integrator m; // a slow but real turn: too fast to be drift
        for (int i = 0; i < 750; ++i) m.add(0.0f, -0.3f, kDt);
        m.take(right, up);
        check(m.bias_yaw() == 0.0f && near(right, 0.9f, 0.01f), "a steady turn is not taken for drift");
    }
    {
        p2gyro::Integrator m;
        m.add(0.0f, -2.0f, 10.0f);
        m.take(right, up);
        check(right <= 0.11f, "a gap between samples is not one long turn");
        m.add(NAN, 1.0f, kDt);
        m.add(1.0f, INFINITY, kDt);
        m.add(1.0f, 1.0f, NAN);
        m.add(1.0f, 1.0f, -1.0f);
        m.take(right, up);
        check(right == 0.0f && up == 0.0f, "bad samples are dropped");
    }
}

void test_pointer()
{
    using p2gyro::Pointer;
    Pointer p;
    check(p.x == Pointer::kRestX && p.y == Pointer::kRestY, "starts recentred");
    check(!p.placed, "and for the game to place");
    p.set(0.0f, 0.5f);
    p.move(30.0f * 0.01745329f, 0.0f, 1.5f);
    check(p.x > 0.99f && near(p.y, 0.5f, 1.0e-5f), "30 degrees cross the view");
    p.set(0.5f, 0.5f);
    p.move(0.0f, 0.1f, 2.0f);
    const float dy = 0.5f - p.y;
    p.set(0.5f, 0.5f);
    p.move(0.1f, 0.0f, 2.0f);
    check(dy > 0.0f && near(dy, (p.x - 0.5f) * 2.0f, 1.0e-5f), "up moves up, by the same distance on screen");
    p.move(100.0f, -100.0f, 1.0f);
    check(p.x < 1.0f && p.y < 1.0f && p.x > 0.99f && p.y > 0.99f, "stays inside the view");
    p.set(NAN, 0.2f);
    check(p.x > 0.99f, "not-a-number is ignored");
    p.recentre();
    check(p.x == Pointer::kRestX && p.y == Pointer::kRestY, "recentres");
}

void test_owner()
{
    p2gyro::Owner o;
    check(!o.mouse(false, 0.0f, 0.0f, true, true), "no mouse: gyro");
    check(o.mouse(true, 0.5f, 0.5f, false, false), "mouse alone: mouse");
    check(o.mouse(true, 0.5f, 0.5f, true, false), "gyro at rest: still the mouse");
    check(!o.mouse(true, 0.5f, 0.5f, true, true), "the gyro moved last");
    check(!o.mouse(true, 0.5f, 0.5f, true, false), "and keeps the cursor");
    check(o.mouse(true, 0.6f, 0.5f, true, true), "until the mouse moves");
    check(o.mouse(true, 0.6f, 0.5f, false, false), "gyro gone: mouse");
}

void test_project()
{
    // Looking down -Z from (0, 100, 200), tilted down so the ray meets the ground.
    const float s = std::sin(0.5f), c = std::cos(0.5f);
    const float eye[3]     = {0.0f, 100.0f, 200.0f};
    const float view[3][4] = {{1.0f, 0.0f, 0.0f, -eye[0]},
                              {0.0f, c, -s, -(c * eye[1] - s * eye[2])},
                              {0.0f, s, c, -(s * eye[1] + c * eye[2])}};
    float e[3], d[3], x = 0.0f, z = 0.0f, nx = 0.0f, ny = 0.0f;
    p2pointer::picture_ray(view, 30.0f, 1.6f, 0.4f, -0.3f, e, d);
    check(p2pointer::ray_ground(e, d, 5.0f, x, z), "the ray meets the ground");
    const float point[3] = {x, 5.0f, z};
    check(p2pointer::project(view, 30.0f, 1.6f, point, nx, ny) && near(nx, 0.4f, 1.0e-3f) && near(ny, -0.3f, 1.0e-3f),
          "project undoes picture_ray");
    p2gyro::rest_point(view, 10.0f, 20.0f, 50.0f, x, z);
    check(near(x, 10.0f, 1.0e-3f) && near(z, -30.0f, 1.0e-3f), "a recentred cursor is ahead, away from the camera");
    const float down[3][4] = {{1, 0, 0, 0}, {0, 0, -1, 0}, {0, 1, 0, 0}}; // looking straight down
    p2gyro::rest_point(down, 0.0f, 0.0f, 50.0f, x, z);
    check(near(x, 0.0f, 1.0e-3f) && near(z, -50.0f, 1.0e-3f), "also from straight above");
    const float behind[3] = {0.0f, 100.0f, 400.0f};
    check(!p2pointer::project(view, 30.0f, 1.6f, behind, nx, ny), "nothing behind the camera");
}

// A virtual controller with a gyro: the events carry the axes and time stamps the host side reads.
void test_sdl_events()
{
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD | SDL_INIT_EVENTS)) {
        std::printf("SKIP: SDL_Init: %s\n", SDL_GetError());
        return;
    }
    SDL_VirtualJoystickSensorDesc sensor{};
    sensor.type = SDL_SENSOR_GYRO;
    sensor.rate = 250.0f;
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type     = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes    = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.nsensors = 1;
    desc.sensors  = &sensor;
    desc.name     = "Virtual gyro pad";
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    SDL_Gamepad* pad        = id != 0 ? SDL_OpenGamepad(id) : nullptr;
    check(pad != nullptr, "opens the virtual controller");
    if (pad != nullptr) {
        check(SDL_GamepadHasSensor(pad, SDL_SENSOR_GYRO), "it has a gyro");
        check(SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_GYRO, true), "the gyro switches on");
        p2gyro::Integrator m;
        Uint64 last      = 0;
        int samples      = 0;
        const Uint64 kNs = 4000000; // 250 Hz
        for (int i = 0; i <= 125; ++i) {
            const float data[3] = {0.5f, -1.0f - 0.1f * static_cast<float>(i & 1), 0.0f};
            SDL_SendJoystickVirtualSensorData(SDL_GetGamepadJoystick(pad), SDL_SENSOR_GYRO, 1000000 + kNs * static_cast<Uint64>(i), data, 3);
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type != SDL_EVENT_GAMEPAD_SENSOR_UPDATE || event.gsensor.which != id
                    || event.gsensor.sensor != SDL_SENSOR_GYRO) {
                    continue;
                }
                const Uint64 stamp = event.gsensor.sensor_timestamp;
                m.add(event.gsensor.data[0], event.gsensor.data[1],
                      last != 0 && stamp > last ? static_cast<float>(static_cast<double>(stamp - last) * 1.0e-9) : 0.0f);
                last = stamp;
                ++samples;
            }
        }
        float right = 0.0f, up = 0.0f;
        m.take(right, up);
        check(samples == 126, "every sample arrives as an event");
        check(near(right, 0.525f, 0.01f) && near(up, 0.25f, 0.01f), "the events add up to the turn");
        SDL_CloseGamepad(pad);
    }
    if (id != 0) {
        SDL_DetachVirtualJoystick(id);
    }
    SDL_Quit();
}

// Opt-in: off by default, and nothing that sets options for the player (the first-run presets, the
// config migration) mentions it. Read from the sources, since the settings need the whole launcher.
std::string source(const char* path)
{
    std::ifstream in(std::string(MPPM_SOURCE_DIR "/") + path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void test_opt_in()
{
    const std::string settings = source("port/launcher/settings.cpp");
    const std::string presets  = source("port/launcher/ui/preset.cpp");
    const std::string launcher = source("port/launcher/launcher.cpp");
    check(!settings.empty() && !launcher.empty() && presets.find("kModernValues") != std::string::npos, "reads the sources");
    check(settings.find("{\"input.gyroAim\", false}") != std::string::npos, "gyro aiming is off by default");
    check(presets.find("gyroAim") == std::string::npos, "no preset sets it");
    check(launcher.find("gyroAim") == std::string::npos, "nor does the config migration");
}

} // namespace

int main()
{
    test_opt_in();
    test_integrator();
    test_pointer();
    test_owner();
    test_project();
    test_sdl_events();
    if (sFailures == 0) {
        std::printf("gyro_aim_test: all passed\n");
        return 0;
    }
    std::printf("gyro_aim_test: %d failed\n", sFailures);
    return 1;
}
