// Mouse pointer aim, host side (input.pointerAim; design in port/include/p2_pointer_aim.h).
// Turns the mouse into a point of the game's picture for port/game/pointer_aim.cpp.
//
// Test hook: MPPM_POINTER_AIM_TEST=fx,fy (fractions of the picture) stands in for the mouse and
// skips the focus checks, so a headless run (hidden desktop, no real pointer) can aim. It still
// needs the setting on (MPPM_POINTER_AIM=1 or --cvar input.pointerAim=true).

#include "settings.hpp"
#include "ui/ui.hpp"

#include <p2_pointer_aim.h>

#include <aurora/lib/window.hpp>
#include <dolphin/gx/GXAurora.h>
#include <dolphin/pad.h>

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

struct TestPoint {
    bool set = false;
    float x  = 0.0f;
    float y  = 0.0f;
};

const TestPoint& test_point() {
    static const TestPoint point = [] {
        TestPoint p;
        if (const char* env = std::getenv("MPPM_POINTER_AIM_TEST")) {
            p.set = std::sscanf(env, "%f,%f", &p.x, &p.y) == 2;
        }
        return p;
    }();
    return point;
}

// The first port a keyboard drives (the mouse sits next to it), else Player 1.
int mouse_port() {
    for (u32 port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        u32 count = 0;
        if (PADGetKeyButtonBindings(port, &count) != nullptr && count > 0) {
            return static_cast<int>(port);
        }
    }
    return 0;
}

// The mouse counts once it has moved inside the window since the window got focus, so a resting
// pointer does not take the cursor away from a controller player who turned the option on.
float sLastX = -1.0f;
float sLastY = -1.0f;
bool sEngaged = false;

} // namespace

extern "C" int p2_host_mouse_port(void) { return mouse_port(); }

extern "C" int p2_host_pointer_aim(float* fx, float* fy, int* port) {
    // Mouse Look's Hold to Look aims the same way while its button is up.
    if (!mppm::settings().input.pointerAim.get() && mppm::settings().input.mouseLook.get() != mppm::MouseLook::Hold) {
        sEngaged = false;
        sLastX   = -1.0f;
        return 0;
    }
    if (const TestPoint& test = test_point(); test.set) {
        *fx   = test.x;
        *fy   = test.y;
        *port = mouse_port();
        return 1;
    }
    SDL_Window* window = aurora::window::get_sdl_window();
    if (window == nullptr) {
        return 0;
    }
    const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
    if ((flags & SDL_WINDOW_INPUT_FOCUS) == 0 || (flags & SDL_WINDOW_MOUSE_FOCUS) == 0) {
        sEngaged = false;
        sLastX   = -1.0f;
        return 0;
    }
    if (mppm::ui::any_document_visible()) {
        return 0; // the launcher has the mouse (and the game's pads are blocked)
    }
    float mx = 0.0f;
    float my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    if (!sEngaged) {
        if (sLastX >= 0.0f && (std::abs(mx - sLastX) > 1.0f || std::abs(my - sLastY) > 1.0f)) {
            sEngaged = true;
        }
        sLastX = mx;
        sLastY = my;
        if (!sEngaged) {
            return 0;
        }
    }
    int ww = 0;
    int wh = 0;
    SDL_GetWindowSize(window, &ww, &wh);
    u32 cw = 0;
    u32 ch = 0;
    AuroraGetRenderSize(&cw, &ch);
    if (!p2pointer::window_to_content(mx, my, static_cast<float>(ww), static_cast<float>(wh), static_cast<float>(cw),
                                      static_cast<float>(ch), *fx, *fy))
    {
        return 0;
    }
    *port = mouse_port();
    return 1;
}
