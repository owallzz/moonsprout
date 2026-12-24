// Mouse in the game's own menus, host side (input.menuPointer; design in port/include/p2_menu_mouse.h).
// Counts the clicks and wheel notches the game window gets while no launcher window is open, and
// maps the pointer into the game's picture for port/game/menu_mouse.cpp.
//
// Test hook: MPPM_MENU_MOUSE_TEST stands in for the mouse (and skips the focus checks), so a
// headless run can point and click. A ';'-separated list of steps, each `<read>:<action>`, where
// read counts calls of p2_host_menu_mouse from 0 and action is `m<fx>,<fy>` (move the pointer
// there, fractions of the picture), `l` (left click), `r` (right click), `u` / `d` (a wheel notch
// up / down), or `b<hex>` (press those PAD_BUTTON_* bits for one read, such as b1000 for Start to
// open the pause menu: not a mouse action, only for getting there). Example:
// MPPM_MENU_MOUSE_TEST="1:m0.5,0.9;600:m0.5,0.45;660:l".

#include "menu_mouse_host.hpp"

#include "settings.hpp"
#include "touch_controls.hpp"
#include "ui/ui.hpp"

#include <p2_menu_mouse.h>
#include <p2_pointer_aim.h>

#include <aurora/lib/window.hpp>
#include <dolphin/gx/GXAurora.h>
#include <dolphin/pad.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

struct TestStep {
    unsigned read = 0;
    char action   = 0; // 'm', 'l', 'r', 'u', 'd', 'b'
    unsigned buttons = 0;
    float x       = 0.0f;
    float y       = 0.0f;
};

struct TestScript {
    bool set = false;
    std::array<TestStep, 64> steps{};
    int count = 0;
};

const TestScript& test_script() {
    static const TestScript script = [] {
        TestScript s;
        const char* env = std::getenv("MPPM_MENU_MOUSE_TEST");
        if (env == nullptr || env[0] == '\0') {
            return s;
        }
        s.set = true;
        const char* p = env;
        while (*p != '\0' && s.count < static_cast<int>(s.steps.size())) {
            TestStep step;
            char* end = nullptr;
            step.read = static_cast<unsigned>(std::strtoul(p, &end, 10));
            if (end == p || *end != ':') {
                break;
            }
            p           = end + 1;
            step.action = *p;
            if (step.action == 'm' && std::sscanf(p + 1, "%f,%f", &step.x, &step.y) != 2) {
                break;
            }
            if (step.action == 'b' && std::sscanf(p + 1, "%x", &step.buttons) != 1) {
                break;
            }
            s.steps[s.count++] = step;
            p                  = std::strchr(p, ';');
            if (p == nullptr) {
                break;
            }
            ++p;
        }
        return s;
    }();
    return script;
}

// Counted from SDL events, drained by each p2_host_menu_mouse call.
int sLeft  = 0;
int sRight = 0;
float sWheel = 0.0f;

// Pointer state (the same "has it moved since focus" rule as pointer aim).
float sLastX  = -1.0f;
float sLastY  = -1.0f;
bool sEngaged = false;

// When p2_host_menu_mouse last ran (SDL ticks, ms), and the gap after which queued input is dropped.
Uint64 sLastCall              = 0;
constexpr Uint64 kStaleMs     = 250;

// Test pointer.
unsigned sReads = 0;
bool sTestPointer = false;
float sTestX      = 0.0f;
float sTestY      = 0.0f;

// A mouse button the keyboard layout of `port` binds to a pad button or axis: that binding wins, so
// the menu mouse leaves the button alone (it would press twice).
bool bound(int port, s32 key) {
    u32 count = 0;
    const PADKeyButtonBinding* buttons = PADGetKeyButtonBindings(static_cast<u32>(port), &count);
    for (u32 i = 0; buttons != nullptr && i < count; ++i) {
        if (buttons[i].scancode == key) {
            return true;
        }
    }
    count = 0;
    const PADKeyAxisBinding* axes = PADGetKeyAxisBindings(static_cast<u32>(port), &count);
    for (u32 i = 0; axes != nullptr && i < count; ++i) {
        if (axes[i].scancode == key) {
            return true;
        }
    }
    return false;
}

// Forget the clicks and wheel counted so far, and the pointer until it moves again.
void drop_input() {
    sLeft    = 0;
    sRight   = 0;
    sWheel   = 0.0f;
    sEngaged = false;
    sLastX   = -1.0f;
}

bool window_focused() {
    SDL_Window* window = aurora::window::get_sdl_window();
    return window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

bool game_has_mouse() { return !mppm::ui::any_document_visible(); }

// As they were before the current batch of SDL events (before_events): a click that closes a
// launcher window, or that focuses the game window, is not for the game.
bool sBatchUi      = false;
bool sBatchFocused = false;

int take_wheel() {
    // Whole notches; a touchpad's fractions add up.
    const float whole = std::trunc(sWheel);
    sWheel -= whole;
    return static_cast<int>(whole);
}

} // namespace

namespace mppm::menu_mouse {

void before_events() {
    sBatchUi      = !game_has_mouse();
    sBatchFocused = window_focused();
    if (sBatchUi) {
        drop_input(); // and the pointer moved over the launcher's window is not a move in the game
    }
}

void handle_event(const SDL_Event& event) {
    if (test_script().set || !settings().input.menuPointer.get()) {
        return;
    }
    switch (event.type) {
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (!click_is_for_game()) {
            return; // the launcher's, or a click that only focuses the window
        }
        sEngaged = true; // a click counts as pointing, moved or not
        if (event.button.button == SDL_BUTTON_LEFT) {
            ++sLeft;
        } else if (event.button.button == SDL_BUTTON_RIGHT) {
            ++sRight;
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (sBatchUi || !game_has_mouse() || !sBatchFocused) {
            return; // the launcher's, or scrolling over the window while another app has focus
        }
        sWheel += event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        drop_input();
        break;
    default:
        break;
    }
}

bool click_is_for_game() { return !sBatchUi && game_has_mouse() && sBatchFocused; }

bool game_has_focus() { return game_has_mouse() && window_focused(); }

bool key_bound(int port, int key) { return bound(port, key); }

} // namespace mppm::menu_mouse

extern "C" int p2_host_menu_mouse(int port, P2MenuMouse* out) {
    *out = P2MenuMouse{};
    const unsigned read = sReads++;
    // Pad reads stop during loads; clicks made meanwhile were not aimed at what comes up next.
    const Uint64 now   = SDL_GetTicks();
    const bool stale   = sLastCall != 0 && now - sLastCall > kStaleMs;
    sLastCall          = now;
    if (!mppm::settings().input.menuPointer.get()) {
        drop_input();
        return 0;
    }
    if (stale) {
        drop_input(); // and where the pointer went meanwhile is not a move in a menu
    }

    if (const TestScript& script = test_script(); script.set) {
        for (int i = 0; i < script.count; ++i) {
            const TestStep& step = script.steps[i];
            if (step.read != read) {
                continue;
            }
            switch (step.action) {
            case 'm':
                out->moved   = !sTestPointer || step.x != sTestX || step.y != sTestY;
                sTestPointer = true;
                sTestX       = step.x;
                sTestY       = step.y;
                break;
            case 'l':
                ++out->left;
                break;
            case 'r':
                ++out->right;
                break;
            case 'u':
                ++out->wheel;
                break;
            case 'd':
                --out->wheel;
                break;
            case 'b':
                out->testButtons |= static_cast<int>(step.buttons);
                break;
            default:
                break;
            }
        }
        out->pointer = sTestPointer ? 1 : 0;
        out->fx      = sTestX;
        out->fy      = sTestY;
        return 1;
    }

    SDL_Window* window = aurora::window::get_sdl_window();
    if (window == nullptr || !game_has_mouse() || mppm::touch::owns_pointer()) {
        drop_input(); // and the pointer moved over the launcher's window is not a move in the game
        return 1;
    }
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if ((flags & SDL_WINDOW_INPUT_FOCUS) == 0 || (flags & SDL_WINDOW_MOUSE_FOCUS) == 0) {
        drop_input();
        return 1;
    }
    out->left  = bound(port, PAD_KEY_MOUSE_LEFT) ? 0 : sLeft;
    out->right = bound(port, PAD_KEY_MOUSE_RIGHT) ? 0 : sRight;
    out->wheel = take_wheel();
    sLeft      = 0;
    sRight     = 0;
    float mx = 0.0f;
    float my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    const bool moved = sLastX >= 0.0f && (std::abs(mx - sLastX) > 0.5f || std::abs(my - sLastY) > 0.5f);
    sLastX           = mx;
    sLastY           = my;
    if (moved) {
        sEngaged = true;
    }
    if (!sEngaged) {
        return 1; // a resting pointer does not count until it moves
    }
    int ww = 0;
    int wh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    u32 cw = 0;
    u32 ch = 0;
    AuroraGetRenderSize(&cw, &ch);
    float fx = 0.0f;
    float fy = 0.0f;
    if (!p2pointer::window_to_content(mx, my, static_cast<float>(ww), static_cast<float>(wh), static_cast<float>(cw),
                                      static_cast<float>(ch), fx, fy))
    {
        return 1; // over the bars
    }
    out->pointer = 1;
    out->moved   = moved ? 1 : 0;
    out->fx      = fx;
    out->fy      = fy;
    return 1;
}
