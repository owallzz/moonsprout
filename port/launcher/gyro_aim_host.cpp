// Gyro aiming, host side (input.gyroAim; design in port/include/p2_gyro_aim.h). Switches on the gyro
// of each player's controller and adds up its samples between pad reads. SDL sends every sample as
// an event with the sensor's own time stamp, so no motion is lost between two 30 Hz reads.
//
// Test hook: MPPM_GYRO_AIM_TEST stands in for Player 1's controller on a headless run. A
// ';'-separated list of steps, each `<read>:<right>,<up>` (turn at that many degrees a second from
// that pad read on, a read being 1/30 s) or `<read>:c` (press the recentre button). It still needs
// the setting on (MPPM_GYRO_AIM=1). Example: MPPM_GYRO_AIM_TEST="0:0,0;60:20,0;75:0,0;200:c".

#include "gyro_aim_host.hpp"

#include "settings.hpp"
#include "ui/ui.hpp"

#include <p2_gyro_aim.h>
#include <p2_net.h>

#include <dolphin/pad.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_timer.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

struct Player {
    SDL_JoystickID id = 0; // the controller whose gyro this is, 0 = none
    SDL_SensorType sensor = SDL_SENSOR_INVALID;
    p2gyro::Integrator motion;
    Uint64 lastStamp     = 0;
    bool sensorClock     = false; // lastStamp is the sensor's own, not SDL's
    Uint64 lastRead      = 0;
    float turned         = 0.0f; // until engaged
    bool engaged         = false;
    bool recentreWasDown = false;
};
std::array<Player, PAD_MAX_CONTROLLERS> sPlayers;

// Motion that counts as the player turning the controller: this much in one read, and this much in
// all before the gyro takes the cursor, so a controller left on the table never does.
constexpr float kMovedRadians   = 0.004f;
constexpr float kEngageRadians  = 0.05f;
constexpr Uint64 kStaleMs       = 250; // pad reads stop during loads
constexpr float kRadiansPerDegree = 0.01745329f;

struct TestStep {
    unsigned read = 0;
    bool recentre = false;
    float right   = 0.0f;
    float up      = 0.0f;
};
struct TestScript {
    bool set = false;
    std::array<TestStep, 64> steps{};
    int count = 0;
};

const TestScript& test_script() {
    static const TestScript script = [] {
        TestScript s;
        const char* p = std::getenv("MPPM_GYRO_AIM_TEST");
        s.set         = p != nullptr && p[0] != '\0';
        while (s.set && s.count < static_cast<int>(s.steps.size())) {
            TestStep step;
            char* end = nullptr;
            step.read = static_cast<unsigned>(std::strtoul(p, &end, 10));
            if (end == p || *end != ':') {
                break;
            }
            step.recentre = end[1] == 'c';
            if (!step.recentre && std::sscanf(end + 1, "%f,%f", &step.right, &step.up) != 2) {
                break;
            }
            s.steps[s.count++] = step;
            p                  = std::strchr(end, ';');
            if (p == nullptr) {
                break;
            }
            ++p;
        }
        return s;
    }();
    return script;
}

int read_test(const TestScript& script, P2GyroAim* out) {
    static unsigned sRead = 0;
    static float sRight = 0.0f, sUp = 0.0f;
    const unsigned read = sRead++;
    for (int i = 0; i < script.count; ++i) {
        const TestStep& step = script.steps[i];
        if (step.read != read) {
            continue;
        }
        if (step.recentre) {
            out->recentre = 1;
        } else {
            sRight = step.right;
            sUp    = step.up;
        }
    }
    const float scale = kRadiansPerDegree / 30.0f * static_cast<float>(mppm::settings().input.gyroSensitivity.get()) / 100.0f;
    out->right        = sRight * scale;
    out->up           = sUp * scale;
    out->moved        = sRight != 0.0f || sUp != 0.0f;
    return 1;
}

SDL_Gamepad* gamepad_for_port(int port) {
    const s32 index = PADGetIndexForPort(static_cast<u32>(port));
    return index < 0 ? nullptr : PADGetSDLGamepadForIndex(static_cast<u32>(index));
}

// The controller's gyro: a pair of Joy-Cons has one in each half and none of its own, so the right
// one aims, as in Nintendo's games.
SDL_SensorType gyro_of(SDL_Gamepad* gamepad) {
    for (const SDL_SensorType type : {SDL_SENSOR_GYRO, SDL_SENSOR_GYRO_R, SDL_SENSOR_GYRO_L}) {
        if (gamepad != nullptr && SDL_GamepadHasSensor(gamepad, type)) {
            return type;
        }
    }
    return SDL_SENSOR_INVALID;
}

// Whether the button set for recentring or holding is down. One the player's own layout gives to a
// GameCube input keeps that job and does nothing here.
bool button_down(int port, SDL_Gamepad* gamepad, mppm::GyroButton choice) {
    SDL_GamepadButton button = SDL_GAMEPAD_BUTTON_INVALID;
    switch (choice) {
    case mppm::GyroButton::Off:
        return false;
    case mppm::GyroButton::LeftStick:
        button = SDL_GAMEPAD_BUTTON_LEFT_STICK;
        break;
    case mppm::GyroButton::RightStick:
        button = SDL_GAMEPAD_BUTTON_RIGHT_STICK;
        break;
    case mppm::GyroButton::LeftPaddle:
        button = SDL_GAMEPAD_BUTTON_LEFT_PADDLE1;
        break;
    case mppm::GyroButton::RightPaddle:
        button = SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1;
        break;
    case mppm::GyroButton::Touchpad:
        button = SDL_GAMEPAD_BUTTON_TOUCHPAD;
        break;
    }
    if (button == SDL_GAMEPAD_BUTTON_INVALID || !SDL_GetGamepadButton(gamepad, button)) {
        return false;
    }
    u32 count                        = 0;
    const PADButtonMapping* mappings = PADGetButtonMappings(static_cast<u32>(port), &count);
    for (u32 i = 0; mappings != nullptr && i < count; ++i) {
        if (mappings[i].nativeButton == static_cast<u32>(button)) {
            return false;
        }
    }
    const PADAxisMapping* axes = PADGetAxisMappings(static_cast<u32>(port), &count);
    for (u32 i = 0; axes != nullptr && i < count; ++i) {
        if (axes[i].nativeAxis.nativeAxis < 0 && axes[i].nativeButton == static_cast<s32>(button)) {
            return false;
        }
    }
    return true;
}

// The gyros are off unless in use: they cost a wireless controller battery.
void release(int port) {
    const SDL_JoystickID id     = sPlayers[port].id;
    const SDL_SensorType sensor = sPlayers[port].sensor;
    if (id == 0) {
        return;
    }
    sPlayers[port] = Player{};
    for (const Player& other : sPlayers) {
        if (other.id == id) {
            return; // the controller changed ports, and its new player is using the gyro
        }
    }
    if (SDL_Gamepad* gamepad = SDL_GetGamepadFromID(id)) {
        SDL_SetGamepadSensorEnabled(gamepad, sensor, false);
    }
}

// Samples still in SDL's queue: the pads are read late in the tick, after the last event poll, so
// these belong to this read (and to the buttons as they are now). Taken out, so none counts twice.
void drain_events() {
    SDL_Event events[32];
    int count = 0;
    while ((count = SDL_PeepEvents(events, 32, SDL_GETEVENT, SDL_EVENT_GAMEPAD_SENSOR_UPDATE, SDL_EVENT_GAMEPAD_SENSOR_UPDATE)) > 0) {
        for (int i = 0; i < count; ++i) {
            mppm::gyro_aim::handle_event(events[i]);
        }
    }
}

} // namespace

namespace mppm::gyro_aim {

void handle_event(const SDL_Event& event) {
    if (event.type != SDL_EVENT_GAMEPAD_SENSOR_UPDATE) {
        return;
    }
    for (Player& player : sPlayers) {
        if (player.id == 0 || player.id != event.gsensor.which || event.gsensor.sensor != player.sensor) {
            continue;
        }
        const bool sensorClock = event.gsensor.sensor_timestamp != 0;
        const Uint64 stamp     = sensorClock ? event.gsensor.sensor_timestamp : event.gsensor.timestamp;
        const float dt     = player.lastStamp != 0 && sensorClock == player.sensorClock && stamp > player.lastStamp
                                 ? static_cast<float>(static_cast<double>(stamp - player.lastStamp) * 1.0e-9)
                                 : 0.0f;
        player.lastStamp   = stamp;
        player.sensorClock = sensorClock;
        player.motion.add(event.gsensor.data[0], event.gsensor.data[1], dt);
        return;
    }
}

} // namespace mppm::gyro_aim

extern "C" int p2_host_gyro_aim(int port, P2GyroAim* out) {
    *out = P2GyroAim{};
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) {
        return 0;
    }
    const auto& input = mppm::settings().input;
    if (!input.gyroAim.get() || p2_net_online()) { // online games use Classic aim (p2_pointer_aim.h)
        release(port);
        return 0;
    }
    if (const TestScript& script = test_script(); script.set) {
        return port == 0 ? read_test(script, out) : 0;
    }

    Player& player       = sPlayers[port];
    SDL_Gamepad* gamepad = gamepad_for_port(port);
    const SDL_SensorType sensor = gyro_of(gamepad);
    const SDL_JoystickID id     = sensor != SDL_SENSOR_INVALID ? SDL_GetGamepadID(gamepad) : 0;
    if (id != player.id) {
        release(port);
        if (id != 0 && SDL_SetGamepadSensorEnabled(gamepad, sensor, true)) {
            player.id     = id;
            player.sensor = sensor;
        }
    }
    if (player.id == 0) {
        return 0;
    }

    drain_events();
    float right = 0.0f;
    float up    = 0.0f;
    player.motion.take(right, up);
    const Uint64 now       = SDL_GetTicks();
    const bool stale       = player.lastRead != 0 && now - player.lastRead > kStaleMs;
    player.lastRead        = now;
    const bool recentre    = button_down(port, gamepad, input.gyroRecentre.get());
    const bool pressed     = recentre && !player.recentreWasDown;
    player.recentreWasDown = recentre;
    if (mppm::ui::any_document_visible()) {
        return 0; // the launcher has the controller
    }
    if (stale || button_down(port, gamepad, input.gyroHold.get())) {
        right = 0.0f; // held: turn the controller back without moving the cursor
        up    = 0.0f;
    }
    const float turned = std::sqrt(right * right + up * up);
    out->moved         = turned > kMovedRadians;
    out->recentre      = pressed;
    if (!player.engaged) {
        player.turned += out->moved ? turned : 0.0f;
        player.engaged = pressed || player.turned > kEngageRadians;
        if (!player.engaged) {
            return 0;
        }
        out->fresh = 1;
    }
    const float scale = static_cast<float>(input.gyroSensitivity.get()) / 100.0f;
    out->right        = right * scale;
    out->up           = up * scale;
    return 1;
}
