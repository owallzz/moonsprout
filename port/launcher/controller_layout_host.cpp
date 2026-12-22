// Controller layouts, the host half (mppm/controller_layout.hpp): the pure layouts applied to
// connected controllers through Aurora's PAD API, the per-player Menu Buttons setting, and the
// printed button names that prompts show.
#include "mppm/controller_layout.hpp"

#include "settings.hpp"
#include "touch_controls.hpp"

#include <SDL3/SDL_gamepad.h>
#include <dolphin/pad.h>
#include <fmt/format.h>

#include <algorithm>
#include <cctype>

#include "p2_host.h"

namespace mppm::controls {
namespace {

bool sDefaultsRegistered = false;

SDL_Gamepad* gamepad_for_port(int port) {
    if (port < 0 || port >= PAD_MAX_CONTROLLERS) {
        return nullptr;
    }
    const s32 index = PADGetIndexForPort(static_cast<u32>(port));
    return index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
}

// The controller prompts describe: the port's, else the first connected one (read as unassigned).
SDL_Gamepad* prompt_gamepad(int port, bool& assigned) {
    assigned = true;
    if (SDL_Gamepad* gamepad = gamepad_for_port(port)) {
        return gamepad;
    }
    assigned = false;
    return PADCount() > 0 ? PADGetSDLGamepadForIndex(0) : nullptr;
}

bool is_playstation(SDL_GamepadType type) {
    return type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
}

bool is_xbox(SDL_GamepadType type) {
    return type == SDL_GAMEPAD_TYPE_XBOX360 || type == SDL_GAMEPAD_TYPE_XBOXONE;
}

bool is_switch(SDL_GamepadType type) {
    return type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
           type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT ||
           type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
}

std::string label_for(SDL_Gamepad* gamepad, uint32_t native) {
    if (native == PAD_NATIVE_BUTTON_INVALID) {
        return {};
    }
    const SDL_GamepadType type = gamepad != nullptr ? SDL_GetGamepadType(gamepad) : SDL_GAMEPAD_TYPE_STANDARD;
    const bool gamecube = type == SDL_GAMEPAD_TYPE_GAMECUBE;
    if (native == PAD_NATIVE_BUTTON_LEFT_TRIGGER || native == PAD_NATIVE_BUTTON_RIGHT_TRIGGER) {
        const bool left = native == PAD_NATIVE_BUTTON_LEFT_TRIGGER;
        if (is_playstation(type)) {
            return left ? "L2" : "R2";
        }
        if (is_switch(type)) {
            return left ? "ZL" : "ZR";
        }
        if (gamecube) {
            return left ? "L" : "R";
        }
        return left ? "LT" : "RT";
    }
    if (native >= SDL_GAMEPAD_BUTTON_COUNT) {
        return {};
    }
    const auto button = static_cast<SDL_GamepadButton>(native);
    if (gamepad != nullptr) {
        switch (SDL_GetGamepadButtonLabel(gamepad, button)) {
        case SDL_GAMEPAD_BUTTON_LABEL_A:
            return "A";
        case SDL_GAMEPAD_BUTTON_LABEL_B:
            return "B";
        case SDL_GAMEPAD_BUTTON_LABEL_X:
            return "X";
        case SDL_GAMEPAD_BUTTON_LABEL_Y:
            return "Y";
        case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
            return "Cross";
        case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
            return "Circle";
        case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
            return "Square";
        case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
            return "Triangle";
        default:
            break;
        }
    }
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return "A"; // no label known: the Xbox letters SDL's positions are named after
    case SDL_GAMEPAD_BUTTON_EAST:
        return "B";
    case SDL_GAMEPAD_BUTTON_WEST:
        return "X";
    case SDL_GAMEPAD_BUTTON_NORTH:
        return "Y";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return is_playstation(type) ? "L1" : is_xbox(type) ? "LB" : is_switch(type) ? "L" : "Left shoulder";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return is_playstation(type) ? "R1" : is_xbox(type) ? "RB" : is_switch(type) ? "R" : gamecube ? "Z" : "Right shoulder";
    case SDL_GAMEPAD_BUTTON_START:
        return type == SDL_GAMEPAD_TYPE_XBOXONE ? "Menu"
               : type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5 ? "Options"
               : is_switch(type)                                              ? "+"
                                                                              : "Start";
    case SDL_GAMEPAD_BUTTON_BACK:
        return type == SDL_GAMEPAD_TYPE_XBOXONE ? "View"
               : type == SDL_GAMEPAD_TYPE_PS3   ? "Select"
               : type == SDL_GAMEPAD_TYPE_PS4   ? "Share"
               : type == SDL_GAMEPAD_TYPE_PS5   ? "Create"
               : is_switch(type)                ? "\xe2\x88\x92" // minus
                                                : "Back";
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:
        return is_playstation(type) ? "L3" : gamecube ? "Control Stick" : "Left stick click";
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
        return is_playstation(type) ? "R3" : gamecube ? "C-Stick" : "Right stick click";
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return "D-Pad Up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return "D-Pad Down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return "D-Pad Left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return "D-Pad Right";
    case SDL_GAMEPAD_BUTTON_GUIDE:
        return "Home";
    default:
        break;
    }
    if (const char* name = PADGetNativeButtonName(native); name != nullptr && name[0] != '\0') {
        std::string text = name;
        text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
        return text;
    }
    return {};
}

std::string menu_label(SDL_Gamepad* gamepad) {
    if (gamepad == nullptr) {
        return {};
    }
    if (SDL_GetGamepadType(gamepad) == SDL_GAMEPAD_TYPE_GAMECUBE) {
        return "R + Start"; // no Back button on a GameCube controller
    }
    return label_for(gamepad, SDL_GAMEPAD_BUTTON_BACK);
}

std::string type_name(PADControllerType type, SDL_Gamepad* gamepad) {
    switch (type) {
    case PAD_TYPE_XBOX360:
    case PAD_TYPE_XBOXONE:
        return "Xbox";
    case PAD_TYPE_PS3:
    case PAD_TYPE_PS4:
    case PAD_TYPE_PS5:
        return "PlayStation";
    case PAD_TYPE_SWITCH_PROCON:
        return "Switch Pro";
    case PAD_TYPE_JOYCON_LEFT:
    case PAD_TYPE_JOYCON_RIGHT:
    case PAD_TYPE_JOYCON_PAIR:
        return "Joy-Con";
    case PAD_TYPE_GAMECUBE:
        return "GameCube";
    case PAD_TYPE_NSO_GAMECUBE:
        return "NSO GameCube";
    default:
        break;
    }
    const char* name = gamepad != nullptr ? SDL_GetGamepadName(gamepad) : nullptr;
    return name != nullptr ? std::string(name) : std::string("Controller");
}

} // namespace

void register_defaults() {
    if (sDefaultsRegistered) {
        return;
    }
    sDefaultsRegistered = true;
    // GameCube hardware is left out: Aurora's native tables are the 1:1 layout already. Every call
    // also sets Aurora's shared default axes; ours are the standard ones.
    for (const PADControllerType type : {PAD_TYPE_STANDARD, PAD_TYPE_XBOX360, PAD_TYPE_XBOXONE, PAD_TYPE_PS3,
             PAD_TYPE_PS4, PAD_TYPE_PS5, PAD_TYPE_SWITCH_PROCON, PAD_TYPE_JOYCON_LEFT, PAD_TYPE_JOYCON_RIGHT,
             PAD_TYPE_JOYCON_PAIR})
    {
        const PADDefaultMapping mapping = default_mapping(type);
        PADSetDefaultMapping(&mapping, type);
    }
}

PADControllerType port_type(unsigned port) {
    if (port >= PAD_MAX_CONTROLLERS) {
        return PAD_TYPE_UNKNOWN;
    }
    const s32 index = PADGetIndexForPort(port);
    return index >= 0 ? PADGetControllerTypeForIndex(static_cast<u32>(index)) : PAD_TYPE_UNKNOWN;
}

std::optional<PadLayout> read_layout(unsigned port) {
    u32 buttonCount = 0;
    u32 axisCount = 0;
    const PADButtonMapping* buttons = PADGetButtonMappings(port, &buttonCount);
    const PADAxisMapping* axes = PADGetAxisMappings(port, &axisCount);
    if (buttons == nullptr || axes == nullptr) {
        return std::nullopt;
    }
    PadLayout layout;
    std::copy_n(buttons, std::min<u32>(buttonCount, PAD_BUTTON_COUNT), layout.buttons.begin());
    std::copy_n(axes, std::min<u32>(axisCount, PAD_AXIS_COUNT), layout.axes.begin());
    if (const PADDeadZones* zones = PADGetDeadZones(port)) {
        layout.emulateTriggers = zones->emulateTriggers;
    }
    return layout;
}

void write_layout(unsigned port, const PadLayout& layout) {
    u32 buttonCount = 0;
    u32 axisCount = 0;
    PADButtonMapping* buttons = PADGetButtonMappings(port, &buttonCount);
    PADAxisMapping* axes = PADGetAxisMappings(port, &axisCount);
    if (buttons == nullptr || axes == nullptr) {
        return;
    }
    std::copy_n(layout.buttons.begin(), std::min<u32>(buttonCount, PAD_BUTTON_COUNT), buttons);
    std::copy_n(layout.axes.begin(), std::min<u32>(axisCount, PAD_AXIS_COUNT), axes);
    if (PADDeadZones* zones = PADGetDeadZones(port)) {
        zones->emulateTriggers = layout.emulateTriggers;
    }
}

bool apply_face_preset(unsigned port, FacePreset preset) {
    auto layout = read_layout(port);
    if (!layout || preset == FacePreset::Custom) {
        return false;
    }
    apply_face_preset(*layout, preset);
    write_layout(port, *layout);
    return true;
}

bool apply_shoulder_preset(unsigned port, ShoulderPreset preset) {
    auto layout = read_layout(port);
    if (!layout || preset == ShoulderPreset::Custom || is_gamecube_type(port_type(port))) {
        return false;
    }
    apply_shoulder_preset(*layout, preset);
    write_layout(port, *layout);
    return true;
}

void restore_default_layout(unsigned port) {
    if (!read_layout(port)) {
        return;
    }
    write_layout(port, default_layout(port_type(port)));
}

MenuButtons menu_buttons(unsigned port) {
    return port < PAD_MAX_CONTROLLERS ? settings().input.menuButtons(port).get() : MenuButtons::Match;
}

void set_menu_buttons(unsigned port, MenuButtons mode) {
    if (port < PAD_MAX_CONTROLLERS) {
        settings().input.menuButtons(port).set(mode);
    }
}

uint16_t remap_menu_buttons(unsigned port, uint16_t buttons) {
    if (port >= PAD_MAX_CONTROLLERS) {
        return buttons;
    }
    const MenuButtons mode = menu_buttons(port);
    if (mode == MenuButtons::Match || PADGetIndexForPort(port) < 0 || (port == 0 && mppm::touch::active())) {
        return buttons; // keyboard keys and the on-screen pad are GameCube buttons already
    }
    const auto layout = read_layout(port);
    return layout ? remap_menu_buttons(buttons, mode, &*layout) : buttons;
}

std::string native_button_label(int port, uint32_t native) {
    bool assigned = false;
    return label_for(prompt_gamepad(port, assigned), native);
}

std::string prompt_label(PromptAction action, int port) {
    bool assigned = false;
    SDL_Gamepad* gamepad = prompt_gamepad(port, assigned);
    if (gamepad == nullptr) {
        return {};
    }
    if (action == PromptAction::Menu) {
        return menu_label(gamepad);
    }
    const uint16_t target = action == PromptAction::Confirm ? PAD_BUTTON_A
                            : action == PromptAction::Back  ? PAD_BUTTON_B
                                                            : PAD_BUTTON_Y;
    if (!assigned) {
        // An unassigned controller drives the menus by position (ui/input.cpp, Nintendo layout).
        const uint32_t native = action == PromptAction::Confirm ? SDL_GAMEPAD_BUTTON_EAST
                                : action == PromptAction::Back  ? SDL_GAMEPAD_BUTTON_SOUTH
                                                                : SDL_GAMEPAD_BUTTON_WEST;
        return label_for(gamepad, native);
    }
    const auto layout = read_layout(static_cast<unsigned>(port));
    if (!layout) {
        return {};
    }
    const MenuButtons mode = menu_buttons(static_cast<unsigned>(port));
    for (const auto& m : layout->buttons) {
        if (m.nativeButton != PAD_NATIVE_BUTTON_INVALID &&
            remap_menu_buttons(m.padButton, mode, &*layout) == target)
        {
            return label_for(gamepad, m.nativeButton);
        }
    }
    return {};
}

std::string prompt_label_or(PromptAction action, const char* fallback, int port) {
    std::string label = prompt_label(action, port);
    return label.empty() ? std::string(fallback) : label;
}

std::string summary(unsigned port) {
    u32 count = 0;
    const bool keyboard = PADGetKeyButtonBindings(port, &count) != nullptr;
    SDL_Gamepad* gamepad = gamepad_for_port(static_cast<int>(port));
    if (gamepad == nullptr) {
        return keyboard ? "Keyboard" : "None";
    }
    const PADControllerType type = port_type(port);
    std::string text = type_name(type, gamepad);
    if (const auto layout = read_layout(port)) {
        text += fmt::format(" \xC2\xB7 {}", face_preset_name(detect_face_preset(*layout)));
    }
    if (keyboard) {
        text += " + Keyboard";
    }
    return text;
}

} // namespace mppm::controls

// Game side (port/game/pad_menu_layout.cpp): one port's buttons for this frame, as the game sees them.
extern "C" unsigned short p2_host_menu_pad(unsigned port, unsigned short buttons, int menu, int connected) {
    using namespace mppm::controls;
    static MenuEdgeState sEdge[PAD_MAX_CONTROLLERS];
    if (port == 0) {
        mppm::touch::after_pad_read(menu != 0);
    }
    if (port >= PAD_MAX_CONTROLLERS) {
        return buttons;
    }
    if (connected == 0) {
        menu_edge_reset(sEdge[port], menu != 0);
        return buttons;
    }
    const auto raw = static_cast<uint16_t>(buttons);
    const uint16_t mapped = remap_menu_buttons(port, raw);
    return menu_edge_step(sEdge[port], raw, mapped, menu != 0);
}
