// Mouse Look, host side (input.mouseLook; design in port/include/p2_mouse_look.h). Captures the mouse
// (SDL relative mode) while it turns the camera and hands its motion to port/game/pointer_aim.cpp.
//
// Test hook: MPPM_MOUSE_LOOK_TEST=dx,dy[,first,count] stands in for the mouse on a headless run: it
// moves by dx, dy pixels on each of `count` pad reads in the field, from read `first` on, with the
// look button held, and the focus checks are skipped. It still needs the setting (MPPM_MOUSE_LOOK or
// --cvar input.mouseLook=...).

#include "mouse_look_host.hpp"

#include "settings.hpp"
#include "ui/ui.hpp"

#include <p2_mouse_look.h>
#include <p2_pointer_aim.h>

#include <aurora/lib/window.hpp>
#include <dolphin/gx/GXAurora.h>
#include <dolphin/pad.h>

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace {

using p2look::Mode;

struct TestMotion {
    bool set   = false;
    float dx   = 0.0f;
    float dy   = 0.0f;
    long first = 0;
    long count = 0x7FFFFFFF;
};

const TestMotion& test_motion() {
    static const TestMotion motion = [] {
        TestMotion m;
        if (const char* env = std::getenv("MPPM_MOUSE_LOOK_TEST")) {
            m.set = std::sscanf(env, "%f,%f,%ld,%ld", &m.dx, &m.dy, &m.first, &m.count) >= 2;
        }
        return m;
    }();
    return motion;
}

constexpr Uint64 kStaleMs = 250; // no pad read for this long: a load, or the game is held

bool sCaptured = false;
bool sArmed    = false; // hold: the look button has been seen up in the field
bool sMoved    = false; // direct, push: the mouse moved since the field was entered
Uint64 sLastCall = 0;
long sTestReads  = 0;
Mode sMode       = Mode::Off;
p2look::Aim sAim{p2look::kStartX, p2look::kStartY};
p2look::Pending sPending{};
// hold: where the pointer was when the button went down (the cursor stays there on the picture).
bool sHeldAim  = false;
float sHeldX   = 0.0f;
float sHeldY   = 0.0f;
int sPort      = 0;

void capture(bool on) {
    if (sCaptured == on) {
        return;
    }
    SDL_Window* window = aurora::window::get_sdl_window();
    if (window == nullptr || (!SDL_SetWindowRelativeMouseMode(window, on) && on)) {
        return;
    }
    sCaptured = on;
    sPending  = {};
    SDL_GetRelativeMouseState(nullptr, nullptr); // motion from before the switch
}

void release() {
    capture(false);
    sArmed   = false;
    sMoved   = false;
    sPending = {};
}

bool focused() {
    SDL_Window* window = aurora::window::get_sdl_window();
    return window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

bool bound_anywhere(s32 key) {
    for (u32 port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        u32 count = 0;
        const PADKeyButtonBinding* buttons = PADGetKeyButtonBindings(port, &count);
        if (buttons != nullptr && std::any_of(buttons, buttons + count, [&](const auto& b) { return b.scancode == key; })) {
            return true;
        }
        count = 0;
        const PADKeyAxisBinding* axes = PADGetKeyAxisBindings(port, &count);
        if (axes != nullptr && std::any_of(axes, axes + count, [&](const auto& b) { return b.scancode == key; })) {
            return true;
        }
    }
    return false;
}

// The look button of the hold mode: the right one, or the middle one when the player bound that.
SDL_MouseButtonFlags look_button() {
    return bound_anywhere(PAD_KEY_MOUSE_RIGHT) ? SDL_BUTTON_MMASK : SDL_BUTTON_RMASK;
}

// Height of the game's picture in the window, in the units of the mouse.
float picture_height() {
    int ww = 0;
    int wh = 0;
    if (SDL_Window* window = aurora::window::get_sdl_window()) {
        SDL_GetWindowSize(window, &ww, &wh);
    }
    u32 cw = 0;
    u32 ch = 0;
    AuroraGetRenderSize(&cw, &ch);
    const float w = static_cast<float>(std::max(ww, 1));
    float h       = static_cast<float>(std::max(wh, 1));
    if (cw != 0 && ch != 0) {
        const float scale = std::min(w / static_cast<float>(cw), h / static_cast<float>(ch));
        h                 = static_cast<float>(ch) * scale;
    }
    return h;
}

} // namespace

namespace mppm::mouse_look {

void before_events() {
    if (sCaptured && (SDL_GetTicks() - sLastCall > kStaleMs || mppm::ui::any_document_visible() || !focused())) {
        release();
    }
}

} // namespace mppm::mouse_look

extern "C" int p2_host_mouse_look(int field, int recentre, P2MouseLook* out) {
    *out            = P2MouseLook{};
    sLastCall       = SDL_GetTicks();
    const Mode mode = static_cast<Mode>(mppm::settings().input.mouseLook.get());
    if (mode != sMode) {
        release();
        sMode = mode;
    }
    if (mode == Mode::Off) {
        return 0;
    }
    const TestMotion& test = test_motion();
    if (field == 0 || (!test.set && (!focused() || mppm::ui::any_document_visible()))) {
        release();
        return 1;
    }

    float dx = 0.0f;
    float dy = 0.0f;
    bool look = mode != Mode::Hold;
    if (test.set) {
        const long read = sTestReads++;
        if (read >= test.first && read - test.first < test.count) {
            dx   = test.dx;
            dy   = test.dy;
            look = true;
        }
    }
    if (mode == Mode::Hold) {
        if (!test.set) {
            const bool down = (SDL_GetMouseState(nullptr, nullptr) & look_button()) != 0;
            sArmed          = sArmed || !down; // a button still down from a menu does not count
            look            = down && sArmed;
        }
        if (!look || !sCaptured) {
            sHeldAim = p2_host_pointer_aim(&sHeldX, &sHeldY, &sPort) != 0;
        }
        out->aim = sHeldAim ? 1 : 0;
        out->fx  = sHeldX;
        out->fy  = sHeldY;
    } else {
        sPort = p2_host_mouse_port();
    }
    out->port = sPort;

    capture(look);
    if (!look) {
        return 1;
    }
    if (!test.set) {
        SDL_GetRelativeMouseState(&dx, &dy);
    }
    if (mode != Mode::Hold) {
        // The cursor takes the motion first, the camera what is left. Until the mouse moves, a
        // controller player keeps Classic aim.
        sMoved = sMoved || dx != 0.0f || dy != 0.0f;
        if (recentre != 0) {
            sAim = {p2look::kStartX, p2look::kStartY};
        }
        const float reach      = picture_height() * p2look::kReachOfHeight;
        const p2look::Box& box = mode == Mode::Direct ? p2look::kDirectBox : p2look::kPushBox;
        const p2look::Aim over = p2look::move(sAim, box, dx / reach, dy / reach);
        dx                     = over.x * reach;
        dy                     = over.y * reach;
        out->aim               = sMoved ? 1 : 0;
        out->relative          = 1;
        out->fx                = sAim.x;
        out->fy                = sAim.y;
    }
    const float scale = p2look::kRadPerPixel * static_cast<float>(mppm::settings().input.mouseLookSpeed.get()) / 100.0f;
    sPending.turn += dx * scale;
    sPending.tilt -= dy * scale; // mouse up looks up
    const p2look::Packed packed = p2look::take(sPending);
    out->look                   = packed.any ? 1 : 0;
    out->turn                   = packed.turn;
    out->tilt                   = packed.tilt;
    return 1;
}
