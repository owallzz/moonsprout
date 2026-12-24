// Left click throws, host side (input.clickThrow; design in port/include/p2_click_throw.h). Follows
// the left button over the game window while no launcher window is open.
//
// Test hooks: MPPM_CLICK_THROW_TEST=first,count[,every] stands in for the mouse (and skips the focus
// checks): the button goes down at pad read `first` for `count` reads, again every `every` reads.
// MPPM_CLICK_THROW_LOG=1 prints each time A goes down or up.

#include "click_throw_host.hpp"

#include "menu_mouse_host.hpp"
#include "settings.hpp"

#include <p2_click_throw.h>

#include <dolphin/pad.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>

#include <cstdio>
#include <cstdlib>

namespace {

struct TestClicks {
    bool set       = false;
    unsigned first = 0;
    unsigned count = 0;
    unsigned every = 0;
};

const TestClicks& test_clicks() {
    static const TestClicks clicks = [] {
        TestClicks c;
        if (const char* env = std::getenv("MPPM_CLICK_THROW_TEST")) {
            c.set = std::sscanf(env, "%u,%u,%u", &c.first, &c.count, &c.every) >= 2;
        }
        return c;
    }();
    return clicks;
}

p2click::Clicker sClicker;
unsigned sReads = 0;

void run_test(const TestClicks& test, unsigned read) {
    if (read < test.first) {
        return;
    }
    const unsigned at = test.every != 0 ? (read - test.first) % test.every : read - test.first;
    if (at == 0) {
        sClicker.press();
    } else if (at == test.count) {
        sClicker.release();
    }
}

} // namespace

namespace mppm::click_throw {

void handle_event(const SDL_Event& event) {
    if (test_clicks().set) {
        return;
    }
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        sClicker.drop();
        return;
    }
    if ((event.type != SDL_EVENT_MOUSE_BUTTON_DOWN && event.type != SDL_EVENT_MOUSE_BUTTON_UP) ||
        event.button.button != SDL_BUTTON_LEFT || event.button.which == SDL_TOUCH_MOUSEID)
    {
        return; // not the left button, or a finger that SDL reports as a mouse
    }
    if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        sClicker.release();
    } else if (menu_mouse::click_is_for_game()) {
        sClicker.press();
    }
}

} // namespace mppm::click_throw

extern "C" int p2_host_click_throw(int port, int play) {
    const unsigned read = sReads++;
    const bool was      = sClicker.live;
    if (const TestClicks& test = test_clicks(); test.set) {
        run_test(test, read);
    } else if (!mppm::menu_mouse::game_has_focus()) {
        sClicker.drop();
    }
    if (!mppm::settings().input.clickThrow.get() || mppm::menu_mouse::key_bound(port, PAD_KEY_MOUSE_LEFT)) {
        sClicker.drop();
    }
    const bool held = sClicker.step(play != 0);
    static const bool sLog = std::getenv("MPPM_CLICK_THROW_LOG") != nullptr;
    if (sLog && held != was) {
        std::printf("mppm: click-throw: read %u port %d A %s\n", read, port, held ? "down" : "up");
        std::fflush(stdout); // a run cut off by its timeout keeps its log
    }
    return held ? 1 : 0;
}
