// Free camera self-test: port/include/p2_free_camera.h (dead zone, turn, tilt, zoom, limits, and who
// gets the C-stick). Exit status 0 on pass.
#include "p2_free_camera.h"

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

constexpr float kTick = 1.0f / 30.0f;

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
    check(settings.find("{\"game.freeCamera\", false}") != std::string::npos, "the free camera is off by default");
    check(presets.find("freeCamera") == std::string::npos, "no preset sets it");
    check(launcher.find("freeCamera") == std::string::npos, "nor does the config migration");
}

} // namespace

int main()
{
    using namespace p2freecam;

    check(!steers_camera(false, false) && !steers_camera(false, true), "off: the C-stick is the group's");
    check(steers_camera(true, false), "on: the C-stick is the camera's");
    check(!steers_camera(true, true), "on with Z held: the group's again");

    check(shape(0.0f) == 0.0f && shape(kDeadZone) == 0.0f && shape(-kDeadZone) == 0.0f, "dead zone");
    check(std::fabs(shape(1.0f) - 1.0f) < 1.0e-5f && shape(-1.0f) == -shape(1.0f), "full tilt is full speed, both ways");
    check(shape(5.0f) == shape(1.0f), "never faster than full tilt");
    check(shape(NAN) == 0.0f, "not-a-number is no input");
    float last = 0.0f;
    for (int i = 0; i <= 100; ++i) {
        const float v = shape(static_cast<float>(i) / 100.0f);
        check(v >= last, "more stick is never slower");
        last = v;
    }

    State s = {0.4f, 1.0f};
    check(step(s, 0.0f, 0.0f, false, kTick) == 0.0f && s.pitch == 0.4f && s.zoom == 1.0f, "at rest nothing moves");
    float turned = 0.0f;
    for (int i = 0; i < 30; ++i) turned += step(s, 1.0f, 0.0f, false, kTick);
    check(std::fabs(turned - kTurnSpeed) < 1.0e-3f && s.pitch == 0.4f && s.zoom == 1.0f, "a second to the right");
    check(step(s, -1.0f, 0.0f, false, kTick) < 0.0f, "left turns the other way");

    step(s, 0.0f, 1.0f, false, kTick);
    check(s.pitch < 0.4f && s.zoom == 1.0f, "up looks up: the camera comes down");
    for (int i = 0; i < 300; ++i) step(s, 0.0f, 1.0f, false, kTick);
    check(s.pitch == kMinPitch, "stops above the ground");
    for (int i = 0; i < 300; ++i) step(s, 0.0f, -1.0f, false, kTick);
    check(s.pitch == kMaxPitch, "stops short of straight down");

    s = {0.4f, 1.0f};
    step(s, 0.0f, 1.0f, true, kTick);
    check(s.zoom < 1.0f && s.pitch == 0.4f, "R held: up zooms in and does not tilt");
    for (int i = 0; i < 300; ++i) step(s, 0.0f, 1.0f, true, kTick);
    check(s.zoom == kMinZoom, "closest zoom");
    for (int i = 0; i < 300; ++i) step(s, 0.0f, -1.0f, true, kTick);
    check(s.zoom == kMaxZoom, "furthest zoom");

    test_opt_in();
    if (sFailures == 0) {
        std::printf("free_camera_test: all passed\n");
        return 0;
    }
    std::printf("free_camera_test: %d failed\n", sFailures);
    return 1;
}
