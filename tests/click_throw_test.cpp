// Left click throws (port/include/p2_click_throw.h): which presses reach the game as A.
#include "p2_click_throw.h"

#include <cstdio>
#include <cstdlib>

static int sFailures = 0;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
            ++sFailures;                                                                                               \
        }                                                                                                              \
    } while (0)

using p2click::Clicker;
using p2click::kQuietReads;

static void test_hold()
{
    Clicker c;
    CHECK(!c.step(true));
    c.press();
    CHECK(c.step(true));
    CHECK(c.step(true)); // held: the Pikmin stays in hand
    c.release();
    CHECK(!c.step(true)); // let go: thrown
    CHECK(!c.step(true));
}

static void test_short_clicks()
{
    Clicker c;
    c.press();
    c.release();
    CHECK(c.step(true)); // shorter than a read still counts once
    CHECK(!c.step(true));

    c.press();
    CHECK(c.step(true));
    c.release();
    c.press(); // again before the next read: the game must see A go up in between
    CHECK(!c.step(true));
    CHECK(c.step(true));
    CHECK(c.step(true));
}

static void test_menu_click_never_throws()
{
    Clicker c;
    c.press();
    CHECK(!c.step(false));
    for (int i = 0; i < kQuietReads * 2; ++i) {
        CHECK(!c.step(true)); // still held after the menu closed
    }
    c.release();
    CHECK(!c.step(true));
    c.press();
    CHECK(c.step(true)); // a new press does
}

static void test_double_click_on_a_menu()
{
    Clicker c;
    CHECK(!c.step(false));
    CHECK(!c.step(true));
    c.press(); // the second click, just after the first one closed the menu
    for (int i = 0; i < kQuietReads * 2; ++i) {
        CHECK(!c.step(true));
    }
}

static void test_menu_opens_while_held()
{
    Clicker c;
    c.press();
    CHECK(c.step(true));
    CHECK(!c.step(false));
    for (int i = 0; i < kQuietReads * 2; ++i) {
        CHECK(!c.step(true));
    }
}

static void test_drop()
{
    Clicker c;
    c.press();
    CHECK(c.step(true));
    c.drop();
    CHECK(!c.step(true));
    c.release();
    c.press();
    c.drop(); // before any read saw it
    CHECK(!c.step(true));
}

int main()
{
    test_hold();
    test_short_clicks();
    test_menu_click_never_throws();
    test_double_click_on_a_menu();
    test_menu_opens_while_held();
    test_drop();
    if (sFailures != 0) {
        std::printf("click_throw_test: %d failure(s)\n", sFailures);
        return EXIT_FAILURE;
    }
    std::printf("click_throw_test: all passed\n");
    return EXIT_SUCCESS;
}
