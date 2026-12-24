// Touch controls self-test (port/launcher/touch_layout.hpp): the layout on phone, tablet and
// notched screens, which control a finger takes, and the pad the fingers add up to.
// `ninja -C build-pc touch_controls_test`, then run it.

#include "p2_camera_look.h"
#include "touch_layout.hpp"

#include <cstdio>
#include <utility>

using namespace mppm::touch;

static int sFailures = 0;

#define CHECK(cond)                                                                                                   \
    do {                                                                                                              \
        if (!(cond)) {                                                                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                               \
            ++sFailures;                                                                                              \
        }                                                                                                             \
    } while (0)

static void test_layout()
{
    struct Screen {
        float w, h;
        Edges safe;
    };
    const Screen screens[] = {
        {2400, 1080, {0, 0, 0, 0}},    {2400, 1080, {0, 0, 60, 130}}, {1280, 720, {0, 0, 0, 0}},
        {2048, 1536, {0, 0, 0, 0}},    {2208, 1840, {0, 0, 0, 0}}, // an unfolded foldable
        {960, 1000, {0, 0, 0, 0}},
    };
    for (const Screen& s : screens) {
        for (const int size : {70, 100, 140}) {
            const Layout l = make_layout(s.w, s.h, s.safe, size);
            for (size_t i = 0; i < kControlCount; ++i) {
                const Circle& a = l.controls[i];
                CHECK(a.r > 0);
                CHECK(a.x - a.r >= s.safe.left && a.x + a.r <= s.w - s.safe.right);
                CHECK(a.y - a.r >= s.safe.top && a.y + a.r <= s.h - s.safe.bottom);
                CHECK(hit(l, a.x, a.y, true) == static_cast<Control>(i));
                for (size_t j = i + 1; j < kControlCount; ++j) {
                    const Circle& b = l.controls[j];
                    if (std::hypot(a.x - b.x, a.y - b.y) < a.r + b.r) {
                        std::printf("FAIL %gx%g at %d%%: controls %zu and %zu overlap\n", s.w, s.h, size, i, j);
                        ++sFailures;
                    }
                }
            }
        }
    }
    // No room at all: nothing to hit, and no division by zero.
    const Layout none = make_layout(100, 100, {60, 60, 60, 60}, 100);
    CHECK(hit(none, 10, 90, true) == Control::None);
}

static void test_hit()
{
    const Layout l = make_layout(1600, 720, {}, 100);
    const Circle a = l[Control::A];
    CHECK(hit(l, a.x + a.r * 1.1f, a.y, false) == Control::A); // a little outside still counts
    // The free right side turns the camera in play, and is free in menus.
    CHECK(hit(l, 800, 360, true) == Control::Camera);
    CHECK(hit(l, 800, 360, false) == Control::None);
    CHECK(hit(l, 640, 200, true) == Control::None); // left of it, above the stick's part
    // The free lower left is the stick in play, and free in menus.
    CHECK(hit(l, 480, 400, true) == Control::Stick);
    CHECK(hit(l, 480, 400, false) == Control::None);
    CHECK(hit(l, 480, 200, true) == Control::None);
}

static void test_stick()
{
    const Layout l = make_layout(1600, 720, {}, 100);
    const Circle s = l[Control::Stick];
    Fingers f;
    CHECK(f.down(1, s.x, s.y, l, true) == Control::Stick);
    CHECK(f.pad() == Pad{});
    CHECK(f.move(1, s.x + s.r, s.y));
    CHECK(f.pad().stickX == 127 && f.pad().stickY == 0);
    f.move(1, s.x, s.y - s.r); // up on the screen is up on the stick
    CHECK(f.pad().stickX == 0 && f.pad().stickY == 127);
    // Past PADClamp (15 off each axis, 112 left scaled to 72) a diagonal is still at full speed: the
    // game divides by 54.
    f.move(1, s.x + s.r * 0.7072f, s.y - s.r * 0.7072f);
    const float clamped = static_cast<float>((f.pad().stickX - 15) * 72 / 112);
    CHECK(f.pad().stickX == f.pad().stickY && std::hypot(clamped, clamped) >= 54.0f);
    f.move(1, s.x + s.r * 0.5f, s.y);
    CHECK(f.pad().stickX > 20 && f.pad().stickX < 72); // half way is a walk
    // Far past the rim and a little back: the stick followed, so it already points the other way.
    f.move(1, s.x + s.r * 3, s.y);
    CHECK(f.pad().stickX == 127);
    f.move(1, s.x + s.r * 1.5f, s.y);
    CHECK(f.pad().stickX < 0);
    CHECK(f.down(2, s.x, s.y, l, true) == Control::None); // one thumb per stick
    CHECK(f.up(1) == Control::Stick);
    CHECK(f.pad() == Pad{});
    // Started in free space, it is centred under the thumb.
    CHECK(f.down(3, 480, 400, l, true) == Control::Stick);
    CHECK(f.pad() == Pad{});
    f.move(3, 480 - s.r, 400);
    CHECK(f.pad().stickX == -127);
    f.reset();
    CHECK(f.pad() == Pad{});
}

static void test_camera()
{
    const Layout l = make_layout(1600, 720, {}, 100);
    const Circle s = l[Control::Stick];
    Fingers f;
    // Turn while walking.
    f.down(1, s.x, s.y, l, true);
    f.move(1, s.x, s.y - s.r);
    CHECK(f.down(2, 1000, 250, l, true) == Control::Camera);
    CHECK(f.take_drag() == 0.0f);
    f.move(2, 1030, 300);
    f.move(2, 1050, 200);
    CHECK((f.pad() == Pad{0, 0, 127, 0, 0}));
    CHECK(f.take_drag() == 50.0f && f.take_drag() == 0.0f);
    CHECK(f.down(3, 1000, 250, l, true) == Control::None); // one thumb turns it
    // Over a button it still turns, and presses nothing.
    f.move(2, l[Control::A].x, l[Control::A].y);
    CHECK(f.pad().buttons == 0);
    f.take_drag();
    f.move(2, l[Control::A].x - 10, l[Control::A].y);
    CHECK(f.up(2) == Control::Camera);
    CHECK(f.take_drag() == -10.0f); // a swipe that ended before the read still counts
    f.down(2, 1000, 250, l, true);
    f.move(2, 1100, 250);
    f.reset();
    CHECK(f.take_drag() == 0.0f);

    // Radians to the pad's bytes: nothing is lost in small steps, and a flick ends within two ticks.
    float pending = 0.0f;
    int sum       = 0;
    for (int i = 0; i < 100; ++i) {
        pending += 0.001f;
        sum += p2look::take(pending);
    }
    CHECK(sum >= 32 && sum <= 33);
    pending = -5.0f;
    CHECK(p2look::take(pending) == -127);
    CHECK(p2look::take(pending) <= -126);
    CHECK(p2look::take(pending) >= -1);
    CHECK(p2look::unpack(p2look::pack(0)) == 0.0f);
    CHECK(p2look::unpack(p2look::pack(-127)) == -127 * p2look::kStep);
}

static void test_buttons()
{
    const Layout l = make_layout(1600, 720, {}, 100);
    const auto at  = [&l](Control c) { return l[c]; };
    Fingers f;
    // Walk, hold A and swarm at once.
    f.down(1, at(Control::Stick).x, at(Control::Stick).y, l, true);
    f.move(1, at(Control::Stick).x + at(Control::Stick).r, at(Control::Stick).y);
    f.down(2, at(Control::A).x, at(Control::A).y, l, true);
    f.down(3, at(Control::CStick).x, at(Control::CStick).y, l, true);
    f.move(3, at(Control::CStick).x, at(Control::CStick).y + at(Control::CStick).r);
    CHECK((f.pad() == Pad{kPadA, 127, 0, 0, -127}));
    f.after_read();
    CHECK(f.pad().buttons == kPadA); // still held
    f.move(2, 800, 100);             // sliding off does not let go
    CHECK(f.pad().buttons == kPadA);
    f.up(2);
    CHECK(f.pad().buttons == 0);

    // A tap between two pad reads is seen by exactly one.
    f.down(4, at(Control::B).x, at(Control::B).y, l, true);
    f.up(4);
    CHECK(f.pad().buttons == kPadB);
    f.after_read();
    CHECK(f.pad().buttons == 0);

    const std::array<std::pair<Control, uint16_t>, 8> buttons = {{{Control::A, kPadA}, {Control::B, kPadB},
        {Control::X, kPadX}, {Control::Y, kPadY}, {Control::Z, kPadZ}, {Control::L, kPadL}, {Control::R, kPadR},
        {Control::Start, kPadStart}}};
    f.reset();
    for (const auto& [control, bit] : buttons) {
        CHECK(f.down(9, at(control).x, at(control).y, l, false) == control);
        CHECK(f.pad().buttons == bit);
        CHECK(f.up(9) == control);
        f.after_read();
    }
    CHECK(f.down(9, at(Control::Menu).x, at(Control::Menu).y, l, false) == Control::Menu);
    CHECK(f.pad() == Pad{}); // the launcher's, not the game's
    f.reset();

    // The D-pad: the middle is nothing, and a finger can roll between directions.
    const Circle d = at(Control::DPad);
    f.down(5, d.x, d.y, l, true);
    CHECK(f.pad().buttons == 0);
    f.move(5, d.x, d.y - d.r * 0.7f);
    CHECK(f.pad().buttons == kPadUp);
    f.after_read();
    f.move(5, d.x + d.r * 0.7f, d.y);
    CHECK(f.pad().buttons == kPadRight);
    f.after_read();
    f.move(5, d.x, d.y + d.r * 0.7f);
    CHECK(f.pad().buttons == kPadDown);
    f.after_read();
    f.move(5, d.x - d.r * 0.7f, d.y);
    CHECK(f.pad().buttons == kPadLeft);
    CHECK(!f.move(77, 0, 0) && f.up(77) == Control::None);
}

int main()
{
    test_layout();
    test_hit();
    test_stick();
    test_camera();
    test_buttons();
    if (sFailures != 0) {
        std::printf("touch_controls_test: %d checks failed\n", sFailures);
        return 1;
    }
    std::printf("touch_controls_test: all checks passed\n");
    return 0;
}
