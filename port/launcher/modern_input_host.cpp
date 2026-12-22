// The buttons of Swarm to Cursor and Lock-On and Charge, host side (input.swarmButton,
// input.lockOnButton; the game side is port/game/modern/command.cpp).
//
// Keyboard: V swarms and C locks on, unless the player bound that key to something else.
//
// Test hook: MPPM_MODERN_BUTTONS=<mask> holds them down on port 0 (1 swarm, 2 lock-on).

#include "settings.hpp"
#include "ui/ui.hpp"

#include <mppm/controller_layout.hpp>
#include <p2_host.h>

#include <dolphin/pad.h>

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keyboard.h>

#include <cstdlib>

namespace {

using mppm::ModernButton;

SDL_GamepadButton native(ModernButton button) {
    switch (button) {
    case ModernButton::RightShoulder:
        return SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    case ModernButton::LeftStick:
        return SDL_GAMEPAD_BUTTON_LEFT_STICK;
    case ModernButton::RightStick:
        return SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    default:
        return SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    }
}

bool key_bound(u32 port, s32 scancode) {
    u32 count = 0;
    if (const PADKeyButtonBinding* keys = PADGetKeyButtonBindings(port, &count)) {
        for (u32 i = 0; i < count; ++i) {
            if (keys[i].scancode == scancode) {
                return true;
            }
        }
    }
    count = 0;
    if (const PADKeyAxisBinding* keys = PADGetKeyAxisBindings(port, &count)) {
        for (u32 i = 0; i < count; ++i) {
            if (keys[i].scancode == scancode) {
                return true;
            }
        }
    }
    return false;
}

bool key_down(u32 port, SDL_Scancode scancode) {
    u32 count = 0;
    if (PADGetKeyButtonBindings(port, &count) == nullptr || SDL_GetKeyboardFocus() == nullptr || key_bound(port, scancode)) {
        return false;
    }
    int keys          = 0;
    const bool* state = SDL_GetKeyboardState(&keys);
    return state != nullptr && scancode < keys && state[scancode];
}

} // namespace

// Which of the two are held on `port` (1 swarm, 2 lock-on), for the ones that are on. *taken gets the
// GameCube buttons the same controller buttons are bound to, which they stand in for during play.
extern "C" int p2_host_modern_buttons(int port, int swarm, int lockOn, unsigned short* taken) {
    *taken = 0;
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) {
        return 0;
    }
    static const int sTest = [] {
        const char* env = std::getenv("MPPM_MODERN_BUTTONS");
        return env != nullptr ? std::atoi(env) : 0;
    }();
    int held = port == 0 ? sTest & ((swarm ? 1 : 0) | (lockOn ? 2 : 0)) : 0;

    const u32 p       = static_cast<u32>(port);
    const auto& input = mppm::settings().input;
    // The launcher's windows take the input while open, as they do the rest of the pad.
    const bool blocked = mppm::ui::any_document_visible();
    const s32 index    = PADGetIndexForPort(p);
    if (SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr) {
        const auto layout = mppm::controls::read_layout(p);
        const auto use    = [&](ModernButton button, int bit) {
            const SDL_GamepadButton b = native(button);
            if (layout) {
                *taken |= mppm::controls::pad_button_for(*layout, static_cast<uint32_t>(b));
            }
            if (!blocked && SDL_GetGamepadButton(gamepad, b)) {
                held |= bit;
            }
        };
        if (swarm) {
            use(input.swarmButton.get(), 1);
        }
        if (lockOn) {
            use(input.lockOnButton.get(), 2);
        }
    }
    if (!blocked) {
        if (swarm && key_down(p, SDL_SCANCODE_V)) {
            held |= 1;
        }
        if (lockOn && key_down(p, SDL_SCANCODE_C)) {
            held |= 2;
        }
    }
    return held;
}
