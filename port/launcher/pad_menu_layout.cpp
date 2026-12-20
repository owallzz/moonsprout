// Which ports get the Xbox menu layout in the game's menus (p2_host.h; game side in
// port/game/pad_menu_layout.cpp). Only Xbox pads whose X and B still sit where Aurora's Xbox
// defaults put them: a player who rebound them chose their own layout, menus included.

#include <SDL3/SDL_gamepad.h>
#include <dolphin/pad.h>

#include "p2_host.h"

namespace {

bool on_default_xbox_face(u32 port) {
    u32 count = 0;
    const PADButtonMapping* mappings = PADGetButtonMappings(port, &count);
    if (mappings == nullptr) {
        return false;
    }
    bool bOnWest = false;
    bool xOnEast = false;
    for (u32 i = 0; i < count; ++i) {
        if (mappings[i].padButton == PAD_BUTTON_B) {
            bOnWest = mappings[i].nativeButton == SDL_GAMEPAD_BUTTON_WEST;
        } else if (mappings[i].padButton == PAD_BUTTON_X) {
            xOnEast = mappings[i].nativeButton == SDL_GAMEPAD_BUTTON_EAST;
        }
    }
    return bOnWest && xOnEast;
}

} // namespace

extern "C" unsigned p2_host_xbox_face_ports(void) {
    unsigned ports = 0;
    for (u32 port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        const s32 index = PADGetIndexForPort(port);
        if (index < 0) {
            continue;
        }
        SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(static_cast<u32>(index));
        if (gamepad == nullptr) {
            continue;
        }
        const SDL_GamepadType type = SDL_GetGamepadType(gamepad);
        if ((type == SDL_GAMEPAD_TYPE_XBOX360 || type == SDL_GAMEPAD_TYPE_XBOXONE) && on_default_xbox_face(port)) {
            ports |= 1u << port;
        }
    }
    return ports;
}
