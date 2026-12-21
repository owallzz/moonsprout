// Menu mouse self-test (port/include/p2_menu_mouse.h): pointer mapping, hit test, and the walk /
// click / wheel presses. `ninja -C build-pc menu_mouse_test`, then run it.

#include "p2_menu_mouse.h"

#include <cstdio>
#include <cstdlib>

using namespace p2menumouse;

static int sFailures = 0;

#define CHECK(cond)                                                                                                   \
    do {                                                                                                              \
        if (!(cond)) {                                                                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                               \
            ++sFailures;                                                                                              \
        }                                                                                                             \
    } while (0)

// A column of four options, 40 units tall, like the pause menu.
static const Rect kColumn[4] = {
    {200, 100, 400, 140},
    {200, 150, 400, 190},
    {200, 200, 400, 240},
    {200, 250, 400, 290},
};
// A row of two (yes / no).
static const Rect kRow[2] = {
    {150, 300, 280, 340},
    {330, 300, 460, 340},
};

static Frame menu_frame(const Rect* rects, int count, int current, int hovered)
{
    Frame f;
    f.menu    = true;
    f.pointer = hovered >= 0;
    f.rects   = rects;
    f.count   = count;
    f.current = current;
    f.hovered = hovered;
    return f;
}

static void test_mapping()
{
    CHECK(to_2d_x(0.0f, 0.0f, 608.0f) == 0.0f);
    CHECK(to_2d_x(0.5f, 0.0f, 608.0f) == 304.0f);
    // 16:9-ish widescreen: the window spans -101..709 in 2D units, the centre stays 304.
    CHECK(to_2d_x(0.5f, -101.0f, 709.0f) == 304.0f);
    CHECK(to_2d_x(0.0f, -101.0f, 709.0f) == -101.0f);
    CHECK(to_2d_y(1.0f) == 448.0f);
    const Rect r = rect_from(10, 50, 5, 20);
    CHECK(r.x0 == 5 && r.x1 == 10 && r.y0 == 20 && r.y1 == 50);
}

static void test_hit()
{
    CHECK(hit(kColumn, 4, 300, 120) == 0);
    CHECK(hit(kColumn, 4, 300, 260) == 3);
    CHECK(hit(kColumn, 4, 300, 145) == -1); // the gap between options
    CHECK(hit(kColumn, 4, 100, 120) == -1);
    const Rect hidden[2] = {{0, 0, 0, 0}, {0, 0, 100, 100}};
    CHECK(hit(hidden, 2, 0, 0) == 1); // a hidden option (no area) never matches
    CHECK(step_toward(kColumn[0], kColumn[2]) == Dir::Down);
    CHECK(step_toward(kColumn[3], kColumn[1]) == Dir::Up);
    CHECK(step_toward(kRow[0], kRow[1]) == Dir::Right);
    CHECK(step_toward(kRow[1], kRow[0]) == Dir::Left);
}

// Overlapping text boxes are cut halfway; separate options are left alone.
static void test_separate()
{
    Rect rows[3] = {{100, 100, 400, 176}, {100, 165, 400, 241}, {100, 300, 400, 340}};
    separate(rows, 3);
    CHECK(rows[0].y1 == rows[1].y0);
    CHECK(rows[0].y1 > 165.0f && rows[0].y1 < 176.0f);
    CHECK(rows[2].y0 == 300.0f && rows[2].y1 == 340.0f);
    CHECK(hit(rows, 3, 200, 170) == (170.0f < rows[0].y1 ? 0 : 1));
    Rect pair[2] = {{100, 300, 300, 340}, {250, 300, 450, 340}};
    separate(pair, 2);
    CHECK(pair[0].x1 == 275.0f && pair[1].x0 == 275.0f);
    const Rect around = rect_around({298, 146, 302, 150}, 290, 60);
    CHECK(around.x0 == 155.0f && around.x1 == 445.0f && around.y0 == 118.0f && around.y1 == 178.0f);
}

// Hover walks one step every other read until the selection is there, then stops.
static void test_hover_walk()
{
    Nav nav;
    int current = 0;
    Frame f     = menu_frame(kColumn, 4, current, 2);
    f.moved     = true;
    Press p     = nav.step(f);
    CHECK(p.dir == Dir::Down && !p.a);
    current = 1; // the menu moved
    f       = menu_frame(kColumn, 4, current, 2);
    p       = nav.step(f);
    CHECK(!p.any()); // the gap read
    p = nav.step(f);
    CHECK(p.dir == Dir::Down);
    current = 2;
    f       = menu_frame(kColumn, 4, current, 2);
    CHECK(!nav.step(f).any());
    CHECK(!nav.step(f).any()); // there: nothing, and no A without a click
    // A key moves the selection away while the pointer rests: hover does not pull it back.
    f = menu_frame(kColumn, 4, 3, 2);
    for (int i = 0; i < 10; ++i) {
        CHECK(!nav.step(f).any());
    }
}

// A click on another option walks there, then presses A.
static void test_click_walks_then_a()
{
    Nav nav;
    Frame f = menu_frame(kRow, 2, 0, 1);
    f.left  = 1;
    Press p = nav.step(f);
    CHECK(p.dir == Dir::Right && !p.a);
    f = menu_frame(kRow, 2, 1, 1);
    CHECK(!nav.step(f).any());
    p = nav.step(f);
    CHECK(p.a && p.dir == Dir::None);
    CHECK(!nav.step(f).any());
    CHECK(!nav.step(f).any()); // just once
}

// A click on the selected option is A at once; beside the options it is nothing.
static void test_click_in_place_and_beside()
{
    Nav nav;
    Frame f = menu_frame(kColumn, 4, 1, 1);
    f.left  = 1;
    CHECK(nav.step(f).a);
    Nav nav2;
    Frame g = menu_frame(kColumn, 4, 1, -1);
    g.pointer = true;
    g.left    = 1;
    CHECK(!nav2.step(g).any());
    CHECK(!nav2.step(g).any());
}

// No options reported (a message box): a click is A, a right click B, the wheel Up / Down.
static void test_plain_screen()
{
    Nav nav;
    Frame f;
    f.menu    = true;
    f.pointer = true;
    f.left    = 1;
    CHECK(nav.step(f).a);
    f.left = 0;
    CHECK(!nav.step(f).any());
    f.right = 1;
    CHECK(nav.step(f).b);
    f.right = 0;
    CHECK(!nav.step(f).any());
    f.wheel = -2;
    CHECK(nav.step(f).dir == Dir::Down);
    f.wheel = 0;
    CHECK(!nav.step(f).any());
    CHECK(nav.step(f).dir == Dir::Down); // the second notch, after a gap
    CHECK(!nav.step(f).any());
    CHECK(!nav.step(f).any());
    f.wheel = 9;
    int ups = 0;
    for (int i = 0; i < 20; ++i) {
        ups += nav.step(f).dir == Dir::Up ? 1 : 0;
        f.wheel = 0;
    }
    CHECK(ups == 3); // a fast spin is capped
}

// An option the menu will not select (it skips it, or the key does nothing) ends the walk.
static void test_unreachable()
{
    // Stuck: the selection never moves.
    Nav nav;
    Frame f = menu_frame(kColumn, 4, 0, 3);
    f.moved = true;
    int presses = 0;
    for (int i = 0; i < 40; ++i) {
        presses += nav.step(f).dir != Dir::None ? 1 : 0;
        f.moved = false;
    }
    CHECK(presses == kStuckLimit);

    // Skipped: 1 -> Down -> 3 (the menu jumps over 2) -> would need Up: stop instead of bouncing.
    Nav skip;
    Frame g = menu_frame(kColumn, 4, 1, 2);
    g.moved = true;
    CHECK(skip.step(g).dir == Dir::Down);
    g = menu_frame(kColumn, 4, 3, 2);
    CHECK(!skip.step(g).any());
    CHECK(!skip.step(g).any());
    CHECK(!skip.step(g).any());
}

// A double right click backs out once; a click that lands as a list menu closes waits it out.
static void test_transitions()
{
    Nav nav;
    Frame f = menu_frame(kRow, 2, 0, -1);
    f.right = 2;
    CHECK(nav.step(f).b);
    f.right = 0;
    CHECK(!nav.step(f).any());
    f.right = 1; // the second click of a double click, two reads later
    for (int i = 0; i < 6; ++i) {
        CHECK(!nav.step(f).b);
        f.right = 0;
    }
    // The menu closes (no options reported) with a second click of a double click arriving.
    Frame closed;
    closed.menu    = true;
    closed.pointer = true;
    closed.left    = 1;
    CHECK(!nav.step(closed).any());
    closed.left = 0;
    int presses = 0;
    for (int i = 0; i < kQuietReads + 5; ++i) {
        presses += nav.step(closed).any() ? 1 : 0;
    }
    CHECK(presses == 0);
    closed.left = 1; // a later click on the new screen is A again
    CHECK(nav.step(closed).a);
}

// Leaving the menus forgets everything; a click queued in the field never fires later.
static void test_field_resets()
{
    Nav nav;
    Frame f = menu_frame(kColumn, 4, 0, 3);
    f.moved = true;
    CHECK(nav.step(f).dir == Dir::Down);
    Frame field;
    field.menu  = false;
    field.left  = 1;
    field.right = 1;
    CHECK(!nav.step(field).any());
    Frame back = menu_frame(kColumn, 4, 0, -1);
    for (int i = 0; i < 5; ++i) {
        CHECK(!nav.step(back).any());
    }
}

int main()
{
    test_mapping();
    test_hit();
    test_separate();
    test_hover_walk();
    test_click_walks_then_a();
    test_click_in_place_and_beside();
    test_plain_screen();
    test_unreachable();
    test_transitions();
    test_field_resets();
    if (sFailures != 0) {
        std::printf("menu_mouse_test: %d failure(s)\n", sFailures);
        return EXIT_FAILURE;
    }
    std::printf("menu_mouse_test: all passed\n");
    return EXIT_SUCCESS;
}
