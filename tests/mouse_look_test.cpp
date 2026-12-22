// Mouse Look self-test: port/include/p2_mouse_look.h (the cursor's box, packing the camera motion).
// Exit status 0 on pass.
#include "p2_mouse_look.h"

#include <cmath>
#include <cstdio>

namespace {

int sFailures = 0;

void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++sFailures;
    }
}

bool near(float a, float b, float eps = 1.0e-5f) { return std::fabs(a - b) < eps; }

} // namespace

int main()
{
    using namespace p2look;

    Aim aim  = {kStartX, kStartY};
    Aim over = move(aim, kPushBox, 0.1f, 0.0f);
    check(near(aim.x, kStartX + 0.1f) && over.x == 0.0f && over.y == 0.0f, "push: inside the box only the cursor moves");
    over = move(aim, kPushBox, 2.0f, 0.0f);
    check(near(aim.x, kPushBox.x1) && near(over.x, kStartX + 2.1f - kPushBox.x1), "push: the rest goes to the camera");
    over = move(aim, kPushBox, -0.1f, 0.0f);
    check(over.x == 0.0f && aim.x < kPushBox.x1, "push: coming back moves the cursor at once");

    aim  = {kStartX, kStartY};
    over = move(aim, kDirectBox, 0.03f, 0.0f);
    check(near(aim.x, 0.0f) && near(over.x, 0.03f), "direct: sideways always turns the camera");
    over = move(aim, kDirectBox, 0.0f, -0.01f);
    check(near(aim.y, kStartY - 0.01f) && over.y == 0.0f, "direct: up moves the cursor away first");
    over = move(aim, kDirectBox, 0.0f, -1.0f);
    check(near(aim.y, kDirectBox.y0) && over.y < 0.0f, "direct: then tilts");

    Pending p = {0.0f, 0.0f};
    check(!take(p).any, "at rest nothing is sent");
    p         = {0.1f, -0.05f};
    Packed k  = take(p);
    check(k.any && near(unpack(k.turn), 0.1f, kStep) && near(unpack(k.tilt), -0.05f, kStep), "round trip");
    check(unpack(128) == 0.0f, "128 is no motion");

    float sent = 0.0f;
    p          = {0.0f, 0.0f};
    for (int i = 0; i < 1000; ++i) {
        p.turn += 0.0004f; // far below a unit
        sent += unpack(take(p).turn);
    }
    check(near(sent, 0.4f, kStep), "slow motion adds up");

    p = {5.0f, -5.0f};
    k = take(p);
    check(k.turn == 255 && k.tilt == 1 && p.turn == 0.0f && p.tilt == 0.0f, "a flick is capped and does not run on");
    p = {NAN, 0.0f};
    check(!take(p).any && p.turn == 0.0f, "not-a-number is no motion");

    if (sFailures == 0) {
        std::printf("mouse_look_test: all passed\n");
        return 0;
    }
    std::printf("mouse_look_test: %d failed\n", sFailures);
    return 1;
}
