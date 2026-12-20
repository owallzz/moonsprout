// Menu Confirm and Menu Back (mppm/menu_buttons.hpp). Automatic follows the printed labels on Xbox
// controllers, where Aurora's defaults put the GameCube B (whistle) on X and the GameCube X on B,
// and the game's own A and B everywhere else.

#include "mppm/menu_buttons.hpp"

#include "settings.hpp"

#include <SDL3/SDL_gamepad.h>
#include <dolphin/pad.h>

#include "p2_host.h"

namespace mppm::launcher {
namespace {

constexpr std::uint16_t kFaceButtons = PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_Y;
constexpr int kNoButton = -1;

bool is_xbox(unsigned port) {
    const s32 index = PADGetIndexForPort(port);
    if (index < 0) {
        return false;
    }
    SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(static_cast<u32>(index));
    if (gamepad == nullptr) {
        return false;
    }
    const SDL_GamepadType type = SDL_GetGamepadType(gamepad);
    return type == SDL_GAMEPAD_TYPE_XBOX360 || type == SDL_GAMEPAD_TYPE_XBOXONE;
}

// The native button a setting names on `port`, or kNoButton to keep the game's own button.
int native_for(MenuButton choice, bool xbox, SDL_GamepadButton xboxAuto) {
    switch (choice) {
    case MenuButton::Bottom:
        return SDL_GAMEPAD_BUTTON_SOUTH;
    case MenuButton::Right:
        return SDL_GAMEPAD_BUTTON_EAST;
    case MenuButton::Left:
        return SDL_GAMEPAD_BUTTON_WEST;
    case MenuButton::Top:
        return SDL_GAMEPAD_BUTTON_NORTH;
    case MenuButton::Auto:
    default:
        return xbox ? xboxAuto : kNoButton;
    }
}

// The face bit `native` produces on `port`, or 0 when it isn't bound to a face button.
std::uint16_t face_bit_for(unsigned port, int native) {
    if (native == kNoButton) {
        return 0;
    }
    u32 count = 0;
    const PADButtonMapping* mappings = PADGetButtonMappings(port, &count);
    for (u32 i = 0; mappings != nullptr && i < count; ++i) {
        if (mappings[i].nativeButton == static_cast<u32>(native)) {
            const auto bit = static_cast<std::uint16_t>(mappings[i].padButton);
            return (bit & kFaceButtons) == bit ? bit : 0;
        }
    }
    return 0;
}

// Swaps bits `a` and `b` (single bits) in `buttons`.
std::uint16_t swap_bits(std::uint16_t buttons, std::uint16_t a, std::uint16_t b) {
    if (a == b) {
        return buttons;
    }
    const bool hasA = (buttons & a) != 0;
    const bool hasB = (buttons & b) != 0;
    buttons = static_cast<std::uint16_t>(buttons & ~(a | b));
    return static_cast<std::uint16_t>(buttons | (hasA ? b : 0) | (hasB ? a : 0));
}

} // namespace

std::uint16_t remap_menu_buttons(unsigned port, std::uint16_t buttons) {
    if (port >= PAD_MAX_CONTROLLERS || PADGetIndexForPort(port) < 0) {
        return buttons; // no controller: a keyboard's keys are bound to GameCube buttons directly
    }
    const auto& input = settings().input;
    const bool xbox = is_xbox(port);
    std::uint16_t confirm = face_bit_for(port, native_for(input.menuConfirm.get(), xbox, SDL_GAMEPAD_BUTTON_SOUTH));
    std::uint16_t back = face_bit_for(port, native_for(input.menuBack.get(), xbox, SDL_GAMEPAD_BUTTON_EAST));
    if (confirm == 0) {
        confirm = PAD_BUTTON_A;
    }
    if (back == 0 || back == confirm) {
        back = face_bit_for(port, native_for(MenuButton::Auto, xbox, SDL_GAMEPAD_BUTTON_EAST));
        if (back == 0 || back == confirm) {
            back = confirm == PAD_BUTTON_B ? PAD_BUTTON_A : PAD_BUTTON_B;
        }
    }

    // Confirm's bit to A, then Back's bit (where the first swap left it) to B.
    buttons = swap_bits(buttons, confirm, PAD_BUTTON_A);
    if (back == PAD_BUTTON_A) {
        back = confirm;
    }
    return swap_bits(buttons, back, PAD_BUTTON_B);
}

} // namespace mppm::launcher

extern "C" unsigned short p2_host_menu_buttons(unsigned port, unsigned short buttons) {
    return mppm::launcher::remap_menu_buttons(port, buttons);
}
