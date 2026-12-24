// Controller and keyboard configuration window (docs/launcher/SETTINGS.md 8). Based on Dusklight's
// src/dusk/ui/controller_config.cpp (CC0), without its Twilight Princess action bindings, with
// swap-on-conflict, a timed capture, per-player keyboards alongside controllers, layout presets
// (mppm/controller_layout.hpp), a guided setup and a live preview column.
#include "controller_config.hpp"

#include "mppm/controller_layout.hpp"
#include "mppm/input_defaults.hpp"
#include "settings.hpp"
#include "ui/bool_button.hpp"
#include "ui/dropdown_button.hpp"
#include "ui/input.hpp"
#include "ui/modal.hpp"
#include "ui/number_button.hpp"
#include "ui/pane.hpp"
#include "ui/select_button.hpp"
#include "ui/sound.hpp"
#include "ui/ui.hpp"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_power.h>
#include <SDL3/SDL_timer.h>
#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <span>
#include <string>
#include <utility>

namespace mppm::ui {

// A physical input bound to a GameCube input. Exactly one of the three is set for a bound input;
// none for an unbound one. Keyboard bindings only use `key`; controller button rows only `button`
// (an SDL_GamepadButton, or PAD_NATIVE_BUTTON_LEFT/RIGHT_TRIGGER for a trigger read as a button).
struct BindingSource {
    s32 key = PAD_KEY_INVALID;           // SDL scancode, or PAD_KEY_MOUSE_*
    s32 axis = -1;                       // SDL_GamepadAxis
    PADAxisSign sign = AXIS_SIGN_POSITIVE;
    s32 button = -1;

    bool bound() const { return key != PAD_KEY_INVALID || axis >= 0 || button >= 0; }
    bool operator==(const BindingSource&) const = default;
};

namespace {

using Input  = ControllerConfigWindow::Input;
using Device = ControllerConfigWindow::Device;
using controls::PadLayout;

constexpr double kCaptureSeconds = 5.0;  // press-to-bind gives up after this long
constexpr double kGuideSeconds   = 10.0; // a guided step waits longer, then skips
constexpr double kNoticeSeconds  = 4.0;  // "Swapped with ..." stays this long in the info column
constexpr double kRumbleSeconds  = 1.0;  // length of the rumble test
constexpr double kSaveDelay      = 0.6;  // sliders save once they rest this long
constexpr Sint16 kAxisPulled     = 16384; // half travel: same threshold as PADGetNativeAxisPulled
constexpr int kLiveStick         = 9000;  // live preview: a stick counts as moved past this
constexpr int kLiveTrigger       = 6000;  // live preview: a trigger counts as touched past this

double now_seconds() {
    return static_cast<double>(SDL_GetTicksNS()) / 1e9;
}

// ---- GameCube inputs ---------------------------------------------------------------------------

// One GameCube input as the window presents it: the Pikmin 2 action first (checked against the
// game code: naviState.cpp for the captain, playCamera.cpp for the camera), the GameCube name as a
// badge, the glyph drawn in its row and the part of the info-column diagram it lights.
struct InputInfo {
    Input input;
    const char* action;    // row label, e.g. "Throw / Pluck" or "Up" (under a stick heading)
    const char* gc;        // GameCube name, e.g. "A", "D-Pad Up", "Control Stick Up"
    const char* hint;      // what it does, in a sentence
    const char* shortName; // a word for the face-button summary, e.g. "Throw"
    const char* glyph;     // pad-glyph class
    const char* glyphRml;  // glyph content: a letter, or an icon codepoint for .icon-glyph
    bool glyphIcon;
    const char* part;      // diagram part
    const char* direction; // stick lean for direction rows
};

constexpr const char* kArrowUp    = "&#xe5d8;";
constexpr const char* kArrowDown  = "&#xe5db;";
constexpr const char* kArrowLeft  = "&#xe5c4;";
constexpr const char* kArrowRight = "&#xe5c8;";

// clang-format off
constexpr InputInfo kInputs[] = {
    {{false, PAD_BUTTON_A},     "Throw / Pluck",   "A",     "Throw Pikmin, pluck sprouts and punch. Confirms in menus.", "Throw",   "glyph-a",     "A", false, "a",     ""},
    {{false, PAD_BUTTON_B},     "Whistle",         "B",     "Call Pikmin with the whistle. Backs out of menus.",       "Whistle", "glyph-b",     "B", false, "b",     ""},
    {{false, PAD_BUTTON_X},     "Dismiss",         "X",     "Dismiss your group so the Pikmin sort by colour.",       "Dismiss", "glyph-x",     "X", false, "x",     ""},
    {{false, PAD_BUTTON_Y},     "Switch Captain",  "Y",     "Switch to the other captain.",                           "Switch",  "glyph-y",     "Y", false, "y",     ""},
    {{false, PAD_BUTTON_START}, "Pause",           "Start", "Open the pause menu.",                                   "Pause",   "glyph-start", "",  false, "start", ""},
    {{false, PAD_TRIGGER_L},    "Center Camera",   "L",     "Put the camera behind your captain. A light press makes it follow.", "Camera", "glyph-l", "L", false, "l", ""},
    {{false, PAD_TRIGGER_R},    "Zoom",            "R",     "Zoom the camera in and out.",                            "Zoom",    "glyph-r",     "R", false, "r",     ""},
    {{false, PAD_TRIGGER_Z},    "Camera Angle",    "Z",     "Change the camera angle.",                               "Angle",   "glyph-z",     "Z", false, "z",     ""},
    {{false, PAD_BUTTON_UP},    "Bitter Spray",    "D-Pad Up",    "Use an ultra-bitter spray.",                       "Bitter",  "glyph-dpad", kArrowUp,    true, "dpad-up",    ""},
    {{false, PAD_BUTTON_DOWN},  "Spicy Spray",     "D-Pad Down",  "Use an ultra-spicy spray.",                        "Spicy",   "glyph-dpad", kArrowDown,  true, "dpad-down",  ""},
    {{false, PAD_BUTTON_LEFT},  "Switch Pikmin",   "D-Pad Left",  "Choose which Pikmin to throw.",                    "Pikmin",  "glyph-dpad", kArrowLeft,  true, "dpad-left",  ""},
    {{false, PAD_BUTTON_RIGHT}, "Switch Pikmin",   "D-Pad Right", "Choose which Pikmin to throw.",                    "Pikmin",  "glyph-dpad", kArrowRight, true, "dpad-right", ""},
    {{true, PAD_AXIS_LEFT_Y_POS},  "Up",    "Control Stick Up",    "Move your captain.",       "Move",  "glyph-stick",  kArrowUp,    true, "stick",  "up"},
    {{true, PAD_AXIS_LEFT_Y_NEG},  "Down",  "Control Stick Down",  "Move your captain.",       "Move",  "glyph-stick",  kArrowDown,  true, "stick",  "down"},
    {{true, PAD_AXIS_LEFT_X_NEG},  "Left",  "Control Stick Left",  "Move your captain.",       "Move",  "glyph-stick",  kArrowLeft,  true, "stick",  "left"},
    {{true, PAD_AXIS_LEFT_X_POS},  "Right", "Control Stick Right", "Move your captain.",       "Move",  "glyph-stick",  kArrowRight, true, "stick",  "right"},
    {{true, PAD_AXIS_RIGHT_Y_POS}, "Up",    "C-Stick Up",          "Steer your Pikmin group.", "Steer", "glyph-cstick", kArrowUp,    true, "cstick", "up"},
    {{true, PAD_AXIS_RIGHT_Y_NEG}, "Down",  "C-Stick Down",        "Steer your Pikmin group.", "Steer", "glyph-cstick", kArrowDown,  true, "cstick", "down"},
    {{true, PAD_AXIS_RIGHT_X_NEG}, "Left",  "C-Stick Left",        "Steer your Pikmin group.", "Steer", "glyph-cstick", kArrowLeft,  true, "cstick", "left"},
    {{true, PAD_AXIS_RIGHT_X_POS}, "Right", "C-Stick Right",       "Steer your Pikmin group.", "Steer", "glyph-cstick", kArrowRight, true, "cstick", "right"},
    {{true, PAD_AXIS_TRIGGER_L},   "Light Press L", "L Pressure", "Half-pressed L: the camera follows your captain.", "Follow", "glyph-l", "L", false, "l", ""},
    {{true, PAD_AXIS_TRIGGER_R},   "Light Press R", "R Pressure", "Half-pressed R (the game reads only the click).", "R",      "glyph-r", "R", false, "r", ""},
};
// clang-format on

const InputInfo& input_info(Input input) {
    for (const InputInfo& info : kInputs) {
        if (info.input == input) {
            return info;
        }
    }
    return kInputs[0];
}

Rml::String long_name(const InputInfo& info) {
    return info.input.axis ? Rml::String(info.gc) : fmt::format("{} ({})", info.action, info.gc);
}

const InputInfo* button_info(u16 padButton) {
    for (const InputInfo& info : kInputs) {
        if (!info.input.axis && info.input.id == padButton) {
            return &info;
        }
    }
    return nullptr;
}

constexpr Input kCore[] = {{false, PAD_BUTTON_A}, {false, PAD_BUTTON_B}, {false, PAD_BUTTON_X},
    {false, PAD_BUTTON_Y}, {false, PAD_BUTTON_START}};
constexpr Input kCamera[] = {{false, PAD_TRIGGER_L}, {false, PAD_TRIGGER_R}, {false, PAD_TRIGGER_Z}};
constexpr Input kPikmin[] = {{false, PAD_BUTTON_UP}, {false, PAD_BUTTON_DOWN}, {false, PAD_BUTTON_LEFT},
    {false, PAD_BUTTON_RIGHT}};
constexpr Input kControlStick[] = {{true, PAD_AXIS_LEFT_Y_POS}, {true, PAD_AXIS_LEFT_Y_NEG},
    {true, PAD_AXIS_LEFT_X_NEG}, {true, PAD_AXIS_LEFT_X_POS}};
constexpr Input kCStick[] = {{true, PAD_AXIS_RIGHT_Y_POS}, {true, PAD_AXIS_RIGHT_Y_NEG},
    {true, PAD_AXIS_RIGHT_X_NEG}, {true, PAD_AXIS_RIGHT_X_POS}};
constexpr Input kAnalogTriggers[] = {{true, PAD_AXIS_TRIGGER_L}, {true, PAD_AXIS_TRIGGER_R}};
// Quick Guided Setup, in this order.
constexpr Input kGuideSteps[] = {{false, PAD_BUTTON_A}, {false, PAD_BUTTON_B}, {false, PAD_BUTTON_X},
    {false, PAD_BUTTON_Y}, {false, PAD_TRIGGER_L}, {false, PAD_TRIGGER_R}, {false, PAD_TRIGGER_Z},
    {false, PAD_BUTTON_START}};
constexpr size_t kGuideCount = std::size(kGuideSteps);

bool is_shoulder(Input input) {
    return !input.axis && (input.id == PAD_TRIGGER_L || input.id == PAD_TRIGGER_R);
}

// ---- devices -----------------------------------------------------------------------------------

bool keyboard_active(int port) {
    u32 count = 0;
    return PADGetKeyButtonBindings(static_cast<u32>(port), &count) != nullptr;
}

bool has_controller(int port) {
    return PADGetIndexForPort(static_cast<u32>(port)) >= 0;
}

SDL_Gamepad* gamepad_for_port(int port) {
    const s32 index = PADGetIndexForPort(static_cast<u32>(port));
    return index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
}

Rml::String controller_name(int port) {
    const char* name = PADGetName(static_cast<u32>(port));
    return name != nullptr ? Rml::String(name) : Rml::String("None");
}

Rml::String controller_index_name(u32 index) {
    const char* name = PADGetNameForControllerIndex(index);
    return name != nullptr ? Rml::String(name) : fmt::format("Controller {}", index + 1);
}

// The port a controller (by index) is assigned to, or -1.
int port_of_index(u32 index) {
    for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
        if (PADGetIndexForPort(static_cast<u32>(port)) == static_cast<s32>(index)) {
            return port;
        }
    }
    return -1;
}

bool gamecube_port(int port) {
    return controls::is_gamecube_type(controls::port_type(static_cast<unsigned>(port)));
}

// ---- physical input names ----------------------------------------------------------------------

bool is_playstation(SDL_GamepadType type) {
    return type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5;
}

bool is_xbox(SDL_GamepadType type) {
    return type == SDL_GAMEPAD_TYPE_XBOX360 || type == SDL_GAMEPAD_TYPE_XBOXONE;
}

bool is_nintendo(SDL_GamepadType type) {
    return type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO || type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT ||
           type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT ||
           type == SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
}

// "Left Stick up", "C-Stick Left", "LT", "R2"... for an axis direction of the given controller.
Rml::String native_axis_name(SDL_Gamepad* gamepad, s32 axis, PADAxisSign sign) {
    const SDL_GamepadType type = gamepad != nullptr ? SDL_GetGamepadType(gamepad) : SDL_GAMEPAD_TYPE_UNKNOWN;
    const bool gamecube = type == SDL_GAMEPAD_TYPE_GAMECUBE;
    const bool positive = sign == AXIS_SIGN_POSITIVE;
    switch (static_cast<SDL_GamepadAxis>(axis)) {
    case SDL_GAMEPAD_AXIS_LEFTX:
        return fmt::format("{} {}", gamecube ? "Control Stick" : "Left Stick", positive ? "right" : "left");
    case SDL_GAMEPAD_AXIS_LEFTY: // SDL's y axis points down
        return fmt::format("{} {}", gamecube ? "Control Stick" : "Left Stick", positive ? "down" : "up");
    case SDL_GAMEPAD_AXIS_RIGHTX:
        return fmt::format("{} {}", gamecube ? "C-Stick" : "Right Stick", positive ? "right" : "left");
    case SDL_GAMEPAD_AXIS_RIGHTY:
        return fmt::format("{} {}", gamecube ? "C-Stick" : "Right Stick", positive ? "down" : "up");
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
        return is_playstation(type) ? "L2" : is_xbox(type) ? "LT" : is_nintendo(type) ? "ZL" : gamecube ? "L" : "Left trigger";
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
        return is_playstation(type) ? "R2" : is_xbox(type) ? "RT" : is_nintendo(type) ? "ZR" : gamecube ? "R" : "Right trigger";
    default:
        break;
    }
    if (const char* name = PADGetNativeAxisName({axis, sign}); name != nullptr) {
        return fmt::format("{}{}", name, positive ? "+" : "-");
    }
    return "Unknown";
}

Rml::String native_button_name(int port, s32 button) {
    if (button < 0) {
        return "Not bound";
    }
    const std::string label = controls::native_button_label(port, static_cast<u32>(button));
    return label.empty() ? Rml::String("Unknown") : Rml::String(label);
}

Rml::String key_name(s32 scancode) {
    switch (scancode) {
    case PAD_KEY_INVALID:
        return "Not bound";
    case PAD_KEY_MOUSE_LEFT:
        return "Left click";
    case PAD_KEY_MOUSE_MIDDLE:
        return "Middle click";
    case PAD_KEY_MOUSE_RIGHT:
        return "Right click";
    case PAD_KEY_MOUSE_X1:
        return "Mouse back";
    case PAD_KEY_MOUSE_X2:
        return "Mouse forward";
    case SDL_SCANCODE_RETURN:
        return "Enter";
    default:
        break;
    }
    if (scancode < 0) {
        return "Unknown";
    }
    const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
    return name != nullptr && name[0] != '\0' ? Rml::String(name) : Rml::String("Unknown");
}

// ---- reading and writing bindings --------------------------------------------------------------

PADButtonMapping* button_mapping(int port, u16 button) {
    u32 count = 0;
    PADButtonMapping* mappings = PADGetButtonMappings(static_cast<u32>(port), &count);
    for (u32 i = 0; mappings != nullptr && i < count; ++i) {
        if (mappings[i].padButton == button) {
            return &mappings[i];
        }
    }
    return nullptr;
}

PADAxisMapping* axis_mapping(int port, u16 axis) {
    u32 count = 0;
    PADAxisMapping* mappings = PADGetAxisMappings(static_cast<u32>(port), &count);
    for (u32 i = 0; mappings != nullptr && i < count; ++i) {
        if (mappings[i].padAxis == axis) {
            return &mappings[i];
        }
    }
    return nullptr;
}

const PADAxisMapping* layout_axis(const PadLayout& layout, u16 axis) {
    for (const auto& m : layout.axes) {
        if (m.padAxis == axis) {
            return &m;
        }
    }
    return nullptr;
}

s32 key_for(int port, Input input) {
    u32 count = 0;
    if (input.axis) {
        const PADKeyAxisBinding* keys = PADGetKeyAxisBindings(static_cast<u32>(port), &count);
        for (u32 i = 0; keys != nullptr && i < count; ++i) {
            if (keys[i].padAxis == input.id) {
                return keys[i].scancode;
            }
        }
    } else {
        const PADKeyButtonBinding* keys = PADGetKeyButtonBindings(static_cast<u32>(port), &count);
        for (u32 i = 0; keys != nullptr && i < count; ++i) {
            if (keys[i].padButton == input.id) {
                return keys[i].scancode;
            }
        }
    }
    return PAD_KEY_INVALID;
}

BindingSource layout_source(const PadLayout& layout, Input input) {
    BindingSource source;
    if (input.axis) {
        if (const PADAxisMapping* m = layout_axis(layout, input.id)) {
            if (m->nativeAxis.nativeAxis >= 0) {
                source.axis = m->nativeAxis.nativeAxis;
                source.sign = m->nativeAxis.sign;
            } else if (m->nativeButton >= 0) {
                source.button = m->nativeButton;
            }
        }
        return source;
    }
    const u32 native = controls::native_for(layout, input.id);
    if (native != PAD_NATIVE_BUTTON_INVALID) {
        source.button = static_cast<s32>(native);
    }
    return source;
}

BindingSource source_of(int port, Device device, Input input) {
    if (device == Device::Keyboard) {
        BindingSource source;
        source.key = key_for(port, input);
        return source;
    }
    const auto layout = controls::read_layout(static_cast<unsigned>(port));
    return layout ? layout_source(*layout, input) : BindingSource{};
}

// Returns false when the row cannot hold that kind of input (a controller button row is offered a
// stick direction); the binding is then left unchanged.
bool set_source(int port, Device device, Input input, const BindingSource& source) {
    if (device == Device::Keyboard) {
        if (input.axis) {
            return PADSetKeyAxisBinding(static_cast<u32>(port), {source.key, input.id, 0}) != FALSE;
        }
        return PADSetKeyButtonBinding(static_cast<u32>(port), {source.key, input.id}) != FALSE;
    }
    if (input.axis) {
        PADAxisMapping* m = axis_mapping(port, input.id);
        if (m == nullptr) {
            return false;
        }
        m->nativeAxis   = {source.axis >= 0 ? source.axis : -1, source.axis >= 0 ? source.sign : AXIS_SIGN_POSITIVE};
        m->nativeButton = source.axis >= 0 ? -1 : source.button;
        return true;
    }
    PADButtonMapping* m = button_mapping(port, input.id);
    if (m == nullptr || source.axis >= 0) {
        return false;
    }
    m->nativeButton = source.button >= 0 ? static_cast<u32>(source.button) : PAD_NATIVE_BUTTON_INVALID;
    return true;
}

bool same_input(const BindingSource& a, const BindingSource& b) {
    return (a.key != PAD_KEY_INVALID && a.key == b.key) || (a.axis >= 0 && a.axis == b.axis && a.sign == b.sign) ||
           (a.button >= 0 && a.button == b.button);
}

// Another row of the same player and device already using `source`. The controller's analog
// L / R rows are not on its page (L and R take the trigger themselves), so they never swap.
std::optional<Input> find_conflict(int port, Device device, Input target, const BindingSource& source) {
    for (const InputInfo& info : kInputs) {
        if (device == Device::Controller && info.input.axis &&
            (info.input.id == PAD_AXIS_TRIGGER_L || info.input.id == PAD_AXIS_TRIGGER_R))
        {
            continue;
        }
        if (info.input != target && same_input(source, source_of(port, device, info.input))) {
            return info.input;
        }
    }
    return std::nullopt;
}

// What a controller row shows for a layout (the live one, or the default for the "Default:" hint).
Rml::String layout_label(int port, const PadLayout& layout, Input input) {
    SDL_Gamepad* gamepad = gamepad_for_port(port);
    const BindingSource source = layout_source(layout, input);
    if (source.axis >= 0) {
        return native_axis_name(gamepad, source.axis, source.sign);
    }
    if (source.button >= 0) {
        return native_button_name(port, source.button);
    }
    // Digital L and R are pressed by pushing the analog trigger past its press point.
    if (is_shoulder(input) && layout.emulateTriggers) {
        const PADAxisMapping* analog =
            layout_axis(layout, input.id == PAD_TRIGGER_L ? PAD_AXIS_TRIGGER_L : PAD_AXIS_TRIGGER_R);
        if (analog != nullptr && analog->nativeAxis.nativeAxis >= 0) {
            return fmt::format("{} press", native_axis_name(gamepad, analog->nativeAxis.nativeAxis, analog->nativeAxis.sign));
        }
    }
    return "Not bound";
}

Rml::String binding_label(int port, Device device, Input input) {
    if (device == Device::Keyboard) {
        return key_name(key_for(port, input));
    }
    const auto layout = controls::read_layout(static_cast<unsigned>(port));
    return layout ? layout_label(port, *layout, input) : Rml::String("Not bound");
}

Rml::String default_label(int port, Device device, Input input) {
    if (device == Device::Keyboard) {
        return key_name(launcher::default_key(static_cast<unsigned>(port), input.axis, input.id));
    }
    return layout_label(port, controls::default_layout(controls::port_type(static_cast<unsigned>(port))), input);
}

bool binding_unbound(int port, Device device, Input input) {
    return binding_label(port, device, input) == "Not bound";
}

// Unbinds a row. A controller's L or R also lets go of its analog trigger.
void clear_binding(int port, Device device, Input input) {
    set_source(port, device, input, BindingSource{});
    if (device == Device::Controller && is_shoulder(input)) {
        if (PADAxisMapping* m = axis_mapping(port, input.id == PAD_TRIGGER_L ? PAD_AXIS_TRIGGER_L : PAD_AXIS_TRIGGER_R)) {
            m->nativeAxis = {-1, AXIS_SIGN_POSITIVE};
            m->nativeButton = -1;
        }
    }
}

// ---- polling physical inputs -------------------------------------------------------------------

// Keys that keep their launcher meaning and can never be bound: menu, fullscreen, cancel, clear.
bool reserved_key(int scancode) {
    return scancode == SDL_SCANCODE_F1 || scancode == SDL_SCANCODE_F11 || scancode == SDL_SCANCODE_ESCAPE ||
           scancode == SDL_SCANCODE_DELETE || scancode == SDL_SCANCODE_BACKSPACE ||
           scancode == SDL_SCANCODE_AC_BACK; // Android's Back button
}

// Back opens the menu (ui/input.cpp) and cancels a capture here; Guide belongs to the system.
bool reserved_button(int button) {
    return button == SDL_GAMEPAD_BUTTON_BACK || button == SDL_GAMEPAD_BUTTON_GUIDE;
}

bool key_down(SDL_Scancode scancode) {
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    return keys != nullptr && scancode < count && keys[scancode];
}

bool keyboard_neutral() {
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    for (int i = 0; keys != nullptr && i < count; ++i) {
        if (keys[i]) {
            return false;
        }
    }
    float x = 0.0f;
    float y = 0.0f;
    return SDL_GetMouseState(&x, &y) == 0;
}

// The first key held, or a mouse button other than the left one (left clicks drive the UI).
s32 pressed_key() {
    int count = 0;
    const bool* keys = SDL_GetKeyboardState(&count);
    for (int i = 1; keys != nullptr && i < count; ++i) {
        if (keys[i] && !reserved_key(i)) {
            return i;
        }
    }
    float x = 0.0f;
    float y = 0.0f;
    const SDL_MouseButtonFlags buttons = SDL_GetMouseState(&x, &y);
    for (int button = SDL_BUTTON_MIDDLE; button <= SDL_BUTTON_X2; ++button) {
        if ((buttons & SDL_BUTTON_MASK(button)) != 0) {
            return -(button + 1); // PAD_KEY_MOUSE_MIDDLE (-3) and on
        }
    }
    return PAD_KEY_INVALID;
}

s32 pressed_button(SDL_Gamepad* gamepad) {
    for (int i = 0; gamepad != nullptr && i < SDL_GAMEPAD_BUTTON_COUNT; ++i) {
        if (!reserved_button(i) && SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(i))) {
            return i;
        }
    }
    return -1;
}

// A trigger pulled past half travel: SDL_GAMEPAD_AXIS_LEFT/RIGHT_TRIGGER, or -1.
s32 pulled_trigger(SDL_Gamepad* gamepad) {
    if (gamepad == nullptr) {
        return -1;
    }
    for (const SDL_GamepadAxis axis : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}) {
        if (SDL_GetGamepadAxis(gamepad, axis) >= kAxisPulled) {
            return axis;
        }
    }
    return -1;
}

// The axis direction pushed furthest past half travel. Triggers rest at their minimum, so only
// their positive direction counts.
std::optional<std::pair<s32, PADAxisSign>> pulled_axis(SDL_Gamepad* gamepad) {
    std::optional<std::pair<s32, PADAxisSign>> best;
    int bestMagnitude = kAxisPulled - 1;
    for (int i = 0; gamepad != nullptr && i < SDL_GAMEPAD_AXIS_COUNT; ++i) {
        const int value = SDL_GetGamepadAxis(gamepad, static_cast<SDL_GamepadAxis>(i));
        const bool trigger = i == SDL_GAMEPAD_AXIS_LEFT_TRIGGER || i == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
        if ((trigger && value < 0) || std::abs(value) <= bestMagnitude) {
            continue;
        }
        bestMagnitude = std::abs(value);
        best = std::make_pair(i, value < 0 ? AXIS_SIGN_NEGATIVE : AXIS_SIGN_POSITIVE);
    }
    return best;
}

bool controller_neutral(int port) {
    SDL_Gamepad* gamepad = gamepad_for_port(port);
    return pressed_button(gamepad) < 0 && !pulled_axis(gamepad) &&
           (gamepad == nullptr || !SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_BACK));
}

u16 percent_to_raw(int percent) {
    return static_cast<u16>(std::clamp(percent, 0, 100) * 32767 / 100);
}

int raw_to_percent(u16 raw) {
    return static_cast<int>(std::lround(static_cast<double>(raw) * 100.0 / 32767.0));
}

// How far the physical input bound to a GameCube axis direction is pushed, 0..32767.
int axis_amount(SDL_Gamepad* gamepad, const PadLayout& layout, u16 padAxis) {
    const PADAxisMapping* m = layout_axis(layout, padAxis);
    if (gamepad == nullptr || m == nullptr) {
        return 0;
    }
    if (m->nativeAxis.nativeAxis >= 0) {
        const int value = SDL_GetGamepadAxis(gamepad, static_cast<SDL_GamepadAxis>(m->nativeAxis.nativeAxis)) *
                          static_cast<int>(m->nativeAxis.sign);
        return std::clamp(value, 0, 32767);
    }
    if (m->nativeButton >= 0 && m->nativeButton < SDL_GAMEPAD_BUTTON_COUNT) {
        return SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(m->nativeButton)) ? 32767 : 0;
    }
    return 0;
}

// Whether a mapped native button is down (a trigger read as a button: past its press point).
bool native_down(SDL_Gamepad* gamepad, int port, u32 native) {
    if (gamepad == nullptr || native == PAD_NATIVE_BUTTON_INVALID) {
        return false;
    }
    if (native == PAD_NATIVE_BUTTON_LEFT_TRIGGER || native == PAD_NATIVE_BUTTON_RIGHT_TRIGGER) {
        const bool left = native == PAD_NATIVE_BUTTON_LEFT_TRIGGER;
        const PADDeadZones* zones = PADGetDeadZones(static_cast<u32>(port));
        const int zone = zones == nullptr ? kAxisPulled
                                          : (left ? zones->leftTriggerActivationZone : zones->rightTriggerActivationZone);
        return SDL_GetGamepadAxis(gamepad, left ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > zone;
    }
    return native < SDL_GAMEPAD_BUTTON_COUNT && SDL_GetGamepadButton(gamepad, static_cast<SDL_GamepadButton>(native));
}

// A PlayStation face symbol as a Material Symbols icon (the UI fonts have no geometric shapes).
const char* face_icon(const std::string& label) {
    if (label == "Cross") {
        return "&#xe5cd;";
    }
    if (label == "Circle") {
        return "&#xe836;";
    }
    if (label == "Square") {
        return "&#xe835;";
    }
    if (label == "Triangle") {
        return "&#xe86b;";
    }
    return nullptr;
}

// ---- widgets -----------------------------------------------------------------------------------

// A binding row: [glyph] action / GameCube name ........ bound input [countdown ring]
class BindingRow final : public SelectButton {
public:
    struct Props {
        const InputInfo* info = nullptr;
        Rml::String sub; // line under the action
        std::function<Rml::String()> value;
        std::function<bool()> unbound;
        std::function<bool()> modified;
        std::function<double()> capture; // remaining share of the countdown while capturing, else < 0
        std::function<Rml::String()> prompt;
    };

    BindingRow(Rml::Element* parent, Props props)
        : SelectButton(parent, {.key = props.info->action}), mProps(std::move(props)) {
        mRoot->SetClass("binding-row", true);
        auto* doc = mRoot->GetOwnerDocument();

        auto glyph = doc->CreateElement("pad-glyph");
        glyph->SetClass(mProps.info->glyph, true);
        glyph->SetClass("icon-glyph", mProps.info->glyphIcon);
        glyph->SetInnerRML(mProps.info->glyphRml);
        mRoot->InsertBefore(std::move(glyph), mKeyElem);

        // action + GameCube name stacked in one column
        Rml::Element* label = mRoot->InsertBefore(doc->CreateElement("binding-label"), mKeyElem);
        label->AppendChild(mRoot->RemoveChild(mKeyElem));
        append_text_element(label, "binding-hint", mProps.sub);

        mRing = append(mRoot, "capture-ring");
    }

    void update() override {
        const double remaining = mProps.capture ? mProps.capture() : -1.0;
        const bool capturing = remaining >= 0.0;
        mRoot->SetClass("capturing", capturing);
        set_value_label(capturing ? mProps.prompt() : mProps.value());
        mValueElem->SetClass("unbound", !capturing && mProps.unbound && mProps.unbound());
        set_modified(!capturing && mProps.modified && mProps.modified());
        if (capturing) {
            // A pie that empties clockwise over the capture time.
            const int degrees = static_cast<int>(std::lround(std::clamp(remaining, 0.0, 1.0) * 360.0));
            if (degrees != mRingDegrees) {
                mRingDegrees = degrees;
                mRing->SetProperty("decorator",
                    fmt::format("conic-gradient(#8CE04A 0deg, #8CE04A {0}deg, rgba(255,255,255,16%) {0}deg)", degrees));
            }
        } else {
            mRingDegrees = -1;
        }
        SelectButton::update();
    }

private:
    Props mProps;
    Rml::Element* mRing = nullptr;
    int mRingDegrees = -1;
};

// The controller diagram: an abstract pad drawn with boxes (no artwork), each part named so the
// info column can light it.
constexpr const char* kDiagramRml = R"RML(
<pad-diagram id="pad-diagram">
    <pad-part class="part-z" part="z">Z</pad-part>
    <pad-part class="part-l shoulder" part="l">L</pad-part>
    <pad-part class="part-r shoulder" part="r">R</pad-part>
    <img class="pad-shell" src="res/img/pad.png" />
    <pad-part class="part-stick" part="stick"><pad-knob /></pad-part>
    <pad-part class="part-start" part="start" />
    <pad-part class="part-y" part="y">Y</pad-part>
    <pad-part class="part-x" part="x">X</pad-part>
    <pad-part class="part-b" part="b">B</pad-part>
    <pad-part class="part-a" part="a">A</pad-part>
    <pad-part class="part-dpad dpad-center" part="dpad-center" />
    <pad-part class="part-dpad dpad-up" part="dpad-up" />
    <pad-part class="part-dpad dpad-down" part="dpad-down" />
    <pad-part class="part-dpad dpad-left" part="dpad-left" />
    <pad-part class="part-dpad dpad-right" part="dpad-right" />
    <pad-part class="part-cstick" part="cstick"><pad-knob /></pad-part>
</pad-diagram>
)RML";

constexpr const char* kAllButtonParts = "a b x y z start l r dpad-up dpad-down dpad-left dpad-right";

// Lights `parts` (space-separated) on the diagram with class `cls`, leaning sticks per `leans`.
void light_parts(Rml::Element* diagram, const Rml::String& parts, const char* cls, const char* leanPrefix,
    const std::array<Rml::String, 2>& leans) {
    if (diagram == nullptr) {
        return;
    }
    Rml::ElementList elems;
    diagram->GetElementsByTagName(elems, "pad-part");
    const Rml::String lit = " " + parts + " ";
    for (auto* part : elems) {
        const Rml::String name = part->GetAttribute<Rml::String>("part", "");
        const bool on = !parts.empty() && lit.find(" " + name + " ") != Rml::String::npos;
        part->SetClass(cls, on);
        const Rml::String& lean = name == "stick" ? leans[0] : name == "cstick" ? leans[1] : Rml::String();
        for (const char* dir : {"up", "down", "left", "right"}) {
            part->SetClass(Rml::String(leanPrefix) + dir, on && lean == dir);
        }
    }
}

} // namespace

// ---- window ------------------------------------------------------------------------------------

ControllerConfigWindow::ControllerConfigWindow(int port)
    : Window(Props{.styleSheets = {"res/rml/controller.rcss"}}) {
    // The keyboard defaults and saved bindings must be loaded before anything here reads or saves
    // them; the start menu can open this window before the game's own PADInit.
    launcher::apply_default_keyboard(0, false);
    mRoot->SetClass("controller-config", true);

    // While a binding is being captured, and until the input that finished it is released, keys
    // and gamepad buttons (which arrive as keys) must not navigate. Clicks cancel the capture. The
    // reset key (the GameCube Y, Q by default) clears the focused binding row.
    listen(
        Rml::EventId::Keydown,
        [this](Rml::Event& event) {
            if (mCapture || mSuppressUntilNeutral) {
                event.StopPropagation();
                return;
            }
            const auto key = static_cast<Rml::Input::KeyIdentifier>(
                event.GetParameter<int>("key_identifier", Rml::Input::KI_UNKNOWN));
            if (key == input::kResetKey && clear_focused_row(event.GetTargetElement())) {
                event.StopPropagation();
            }
        },
        true);
    const auto cancelOnPointer = [this](Rml::Event& event) {
        if (mCapture) {
            if (event.GetId() == Rml::EventId::Click) {
                cancel_capture();
            }
            event.StopPropagation();
        }
    };
    listen(Rml::EventId::Click, cancelOnPointer, true);
    listen(Rml::EventId::Mouseover, cancelOnPointer, true);

    const int tabs = std::max(wanted_tab_count(), port + 1);
    for (int p = 0; p < tabs && p < PAD_MAX_CONTROLLERS; ++p) {
        add_tab(fmt::format("Player {}", p + 1), [this, p](Rml::Element* content) {
            if (mCapture && mCapture->port != p) {
                cancel_capture();
            }
            if (p != mActivePort) {
                mPage = Page::Setup;
            }
            build_port_tab(content, p);
        });
        mTabCount = p + 1;
    }
    if (port > 0 && port < mTabCount) {
        set_active_tab(port);
    }
}

ControllerConfigWindow::~ControllerConfigWindow() {
    stop_rumble_test();
    if (mSaveAt != 0.0) {
        PADSerializeMappings();
    }
}

void ControllerConfigWindow::hide(bool close) {
    stop_rumble_test();
    mGuide.reset();
    if (mCapture) {
        mCapture.reset();
    }
    save_now();
    Window::hide(close);
}

bool ControllerConfigWindow::handle_nav_command(Rml::Event& event, NavCommand cmd) {
    if (mCapture || mSuppressUntilNeutral) {
        return true;
    }
    // Left and Right inside the panes move between the columns and stop at the outer ones: past
    // them Window would hand the press to the tab bar, so a stray Right on a binding row (nothing
    // focusable to its right) switched to Player 2's page. The tabs stay on Up and on L / R.
    if ((cmd == NavCommand::Left || cmd == NavCommand::Right) && event.GetTargetElement() != nullptr &&
        event.GetTargetElement()->Closest("content") != nullptr) {
        handle_content_nav(event, cmd);
        return true;
    }
    return Window::handle_nav_command(event, cmd);
}

bool ControllerConfigWindow::consume_close_request() {
    if (mCapture) {
        if (mGuide) {
            stop_guide(false);
        } else {
            cancel_capture();
        }
        return true;
    }
    return false;
}

// Players 1 and 2 always; 3 and 4 once that many controllers are connected, or the port already
// has a controller or keys.
int ControllerConfigWindow::wanted_tab_count() const {
    int count = std::clamp(static_cast<int>(PADCount()), 2, PAD_MAX_CONTROLLERS);
    for (int p = 2; p < PAD_MAX_CONTROLLERS; ++p) {
        if (has_controller(p) || keyboard_active(p)) {
            count = std::max(count, p + 1);
        }
    }
    return count;
}

void ControllerConfigWindow::update() {
    const double now = now_seconds();
    poll_capture();
    if (mRumblePort >= 0 && now >= mRumbleUntil) {
        stop_rumble_test();
    }
    if (mSaveAt != 0.0 && now >= mSaveAt) {
        save_now();
    }
    // A third or fourth controller arrived: its player's tab appears.
    for (int want = wanted_tab_count(); mTabCount < want;) {
        const int p = mTabCount++;
        add_tab(fmt::format("Player {}", p + 1), [this, p](Rml::Element* content) {
            if (mCapture && mCapture->port != p) {
                cancel_capture();
            }
            if (p != mActivePort) {
                mPage = Page::Setup;
            }
            build_port_tab(content, p);
        });
    }
    // Hot-plug, or a device change made on this page: rebuild so the page list matches.
    if (!mCapture && (mRebuildRequested || device_signature(mActivePort) != mSignature)) {
        mRebuildRequested = false;
        rebuild_tab();
    }
    if (mRefocusRestore && visible()) {
        mRefocusRestore = false;
        if (!mLeftItems.empty()) {
            mLeftItems.back()->focus(); // Restore Defaults is always the last row
        }
    }
    if (mNotice != nullptr && mNoticeUntil != 0.0 && now >= mNoticeUntil) {
        clear_notice();
    }
    update_live_preview();
    update_face_diamond();
    update_meters();
    Window::update();
}

// Everything the page list and the setup page depend on: which controller each player has, the
// keyboard state of this player and how many controllers are connected.
u64 ControllerConfigWindow::device_signature(int port) const {
    u64 signature = PADCount();
    for (int p = 0; p < PAD_MAX_CONTROLLERS; ++p) {
        signature = signature * 31 + static_cast<u64>(PADGetIndexForPort(static_cast<u32>(p)) + 1);
    }
    return signature * 2 + (keyboard_active(port) ? 1 : 0);
}

// Rebuilds the current tab and puts the focus back where it was (same row index in the same pane).
void ControllerConfigWindow::rebuild_tab() {
    auto* context = mDocument->GetContext();
    Rml::Element* focused = context != nullptr ? context->GetFocusElement() : nullptr;
    const auto index_of = [focused](const std::vector<Component*>& items) {
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i]->contains(focused)) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    const int leftIndex = index_of(mLeftItems);
    const int middleIndex = index_of(mMiddleItems);
    // The left row whose page is open (it re-renders the middle pane when focused).
    int pageRow = 0;
    for (size_t i = 0; i < mLeftPages.size(); ++i) {
        if (mLeftPages[i] == mPage) {
            pageRow = static_cast<int>(i);
            break;
        }
    }
    refresh_active_tab();
    const auto focus_at = [](const std::vector<Component*>& items, int index) {
        for (int i = std::min(index, static_cast<int>(items.size()) - 1); i >= 0; --i) {
            if (items[i]->focus()) {
                return true;
            }
        }
        return false;
    };
    if (leftIndex >= 0) {
        focus_at(mLeftItems, leftIndex);
    } else if (middleIndex >= 0 && pageRow < static_cast<int>(mLeftItems.size())) {
        mLeftItems[pageRow]->focus(); // renders its page into the middle pane
        mLeftPane->set_selected_item(pageRow);
        if (!focus_at(mMiddleItems, middleIndex)) {
            mLeftItems[pageRow]->focus();
        }
    }
}

void ControllerConfigWindow::build_port_tab(Rml::Element* content, int port) {
    stop_rumble_test();
    mActivePort = port;
    mSignature = device_signature(port);
    mLeftItems.clear();
    mLeftPages.clear();
    mMiddleItems.clear();
    mBindingRows.clear();
    mStickDots = {};
    mStickRings = {};
    mTriggerFills = {};
    mTriggerMarks = {};

    auto& left = add_child<Pane>(content, Pane::Type::Controlled);
    auto& middle = add_child<Pane>(content, Pane::Type::Uncontrolled);
    left.root()->SetClass("pages", true);
    middle.root()->SetClass("page", true);
    mLeftPane = &left;
    mMiddlePane = &middle;
    build_info_pane(content);

    const auto page_row = [this, &left, &middle, port](Component& row, Page page, Info info) -> Component& {
        mLeftItems.push_back(&row);
        mLeftPages.push_back(page);
        left.register_control(row, middle, [this, port, page, info](Pane& pane) {
            if (page != mNoticePage) {
                clear_notice(); // it was about the page being left
            }
            mPage = page;
            set_info(info);
            render_page(pane, port, page);
        });
        return row;
    };

    if (port >= 2) {
        left.add_text("Pikmin 2 is for one or two players.")->SetClass("port-note", true);
    }

    const bool controller = has_controller(port);
    const bool keyboard = keyboard_active(port);
    page_row(left.add_select_button({
                 .key = "Setup",
                 .getValue = [port] { return Rml::String(controls::summary(static_cast<unsigned>(port))); },
             }),
        Page::Setup,
        {.title = "Setup",
         .text = fmt::format("Player {}'s controller and keyboard, the button layout, and a guided setup.", port + 1),
         .parts = kAllButtonParts});
    if (controller) {
        page_row(left.add_group_button({.text = "Customize Bindings"}), Page::Bindings,
            {.title = "Customize Bindings",
             .text = "Choose the controller input for each action. Confirm a row, then press the input.",
             .parts = kAllButtonParts});
    }
    if (keyboard) {
        page_row(left.add_group_button({.text = "Keyboard Keys"}), Page::Keyboard,
            {.title = "Keyboard Keys", .text = "Choose the key for each action and stick direction.",
             .parts = kAllButtonParts});
    }
    if (controller) {
        page_row(left.add_group_button({.text = "Tuning"}), Page::Tuning,
            {.title = "Tuning", .text = "Dead zones, trigger press points and rumble.", .parts = "stick cstick l r"});
    }

    auto& restore = left.add_button(Rml::String("Restore Defaults"));
    restore.root()->SetClass("restore-defaults", true);
    restore.on_pressed([this, port] {
        play_sound(kSoundClick);
        push(std::make_unique<Modal>(Modal::Props{
            .title = "Restore default controls?",
            .bodyText = fmt::format("Player {}'s buttons, sticks, keys and Menu Buttons go back to their defaults. "
                                    "Dead zones and rumble strength stay as they are.",
                port + 1),
            .actions =
                {
                    {.label = "Cancel",
                     .onPressed =
                         [this](Modal& modal) {
                             modal.pop();
                             mRefocusRestore = true;
                         }},
                    {.label = "Restore",
                     .onPressed =
                         [this, port](Modal& modal) {
                             modal.pop();
                             restore_defaults(port);
                             mRefocusRestore = true;
                         }},
                },
            .onDismiss =
                [this](Modal& modal) {
                    modal.pop();
                    mRefocusRestore = true;
                },
        }));
    });
    page_row(restore, Page::Restore,
        {.title = "Restore Defaults",
         .text = fmt::format("Put every binding of Player {} back the way it came, for the controller and the keyboard.", port + 1)});

    // Keep the page that was open before a rebuild, unless its device went away.
    const bool controllerPage = mPage == Page::Bindings || mPage == Page::Tuning;
    if ((controllerPage && !controller) || (mPage == Page::Keyboard && !keyboard)) {
        mPage = Page::Setup;
    }
    set_info({.title = fmt::format("Player {}", port + 1),
              .text = controller && keyboard ? fmt::format("Playing with {} and the keyboard.", controller_name(port))
                      : controller           ? fmt::format("Playing with {}.", controller_name(port))
                      : keyboard             ? Rml::String("Playing with the keyboard.")
                                             : Rml::String("No controller or keyboard. Pick one under Setup.")});
    render_page(middle, port, mPage);
}

void ControllerConfigWindow::build_info_pane(Rml::Element* content) {
    auto& info = add_child<Pane>(content, Pane::Type::Uncontrolled);
    mInfoRoot = info.root();
    mInfoRoot->SetClass("info", true);
    mInfoRoot->SetInnerRML(fmt::format(R"RML(
{}
<info-live id="info-live" />
<face-diamond id="face-diamond" />
<info-title id="info-title" />
<info-text id="info-text" />
<info-note id="info-note" />
<info-notice id="info-notice" />
)RML",
        kDiagramRml));
    mDiagram = mInfoRoot->GetElementById("pad-diagram");
    mInfoTitle = mInfoRoot->GetElementById("info-title");
    mInfoText = mInfoRoot->GetElementById("info-text");
    mInfoHint = mInfoRoot->GetElementById("info-note");
    mNotice = mInfoRoot->GetElementById("info-notice");
    mLive = mInfoRoot->GetElementById("info-live");
    mDiamond = mInfoRoot->GetElementById("face-diamond");
    mLiveParts.clear();
    mDiamondKey.clear();
    // A notice outlives a rebuild of its own player tab (e.g. after Restore Defaults), never a
    // switch to another player: it would describe someone else's controls there.
    if (mNoticeUntil != 0.0 && mNoticePort == mActivePort) {
        set_text_content(mNotice, mNoticeText);
        mNotice->SetClass("shown", true);
    } else {
        mNoticeUntil = 0.0;
    }
    refresh_info();
}

void ControllerConfigWindow::set_info(Info info) {
    mInfo = std::move(info);
    refresh_info();
}

void ControllerConfigWindow::refresh_info() {
    if (mInfoRoot == nullptr) {
        return;
    }
    Info info = mInfo;
    if (mCapture) {
        const InputInfo& in = input_info(mCapture->input);
        const std::string back = controls::prompt_label(controls::PromptAction::Menu, mCapture->port);
        info.title = long_name(in);
        info.text = in.hint;
        info.parts = in.part;
        info.direction = in.direction;
        if (mGuide) {
            info.title = fmt::format("Step {} of {}: {}", mGuide->step + 1, kGuideCount, long_name(in));
            info.text = fmt::format("Press what you want to use to {}.", in.shortName == Rml::String("Throw")
                                                                             ? "throw Pikmin"
                                                                             : Rml::String(in.action));
            info.note = fmt::format("{} skips this step. Esc or a click stops the guide.",
                back.empty() || back == "R + Start" ? Rml::String("Back") : Rml::String(back));
        } else if (mCapture->device == Device::Keyboard) {
            info.note = "Press a key. Esc cancels; Delete or Backspace clears the key.";
        } else {
            const Rml::String press = is_shoulder(mCapture->input) ? "Press a button or pull a trigger"
                                      : mCapture->input.axis      ? "Move a stick or press a button"
                                                                  : "Press a button or pull a trigger";
            info.note = fmt::format("{} on {}. {} or a click cancels; Delete clears it.", press,
                controller_name(mCapture->port),
                back.empty() || back == "R + Start" ? Rml::String("Back") : Rml::String(back));
        }
    }
    set_text_content(mInfoTitle, info.title);
    set_text_content(mInfoText, info.text);
    set_text_content(mInfoHint, info.note);
    light_parts(mDiagram, info.parts, "lit", "lean-", {info.direction, info.direction});
    mDiagram->SetClass("dimmed", !info.parts.empty());
    mDiagram->SetClass("capturing", mCapture.has_value());
}

void ControllerConfigWindow::show_notice(const Rml::String& text) {
    if (mNotice == nullptr) {
        return;
    }
    mNoticeText = text;
    set_text_content(mNotice, text);
    mNotice->SetClass("shown", true);
    mNoticeUntil = now_seconds() + kNoticeSeconds;
    mNoticePort = mActivePort;
    mNoticePage = mPage;
}

void ControllerConfigWindow::clear_notice() {
    mNoticeUntil = 0.0;
    if (mNotice != nullptr) {
        mNotice->SetClass("shown", false);
    }
}

// ---- live preview ------------------------------------------------------------------------------

// The GameCube inputs the active player is pressing right now, lit on the diagram with their
// action named underneath. Off while capturing (the capture owns the diagram then).
void ControllerConfigWindow::update_live_preview() {
    if (mDiagram == nullptr || mLive == nullptr) {
        return;
    }
    Rml::String parts;
    Rml::String text;
    std::array<Rml::String, 2> leans;
    SDL_Gamepad* gamepad = mCapture ? nullptr : gamepad_for_port(mActivePort);
    const auto layout = gamepad != nullptr ? controls::read_layout(static_cast<unsigned>(mActivePort)) : std::nullopt;
    if (layout) {
        const auto add = [&](const InputInfo& info) {
            if ((" " + parts + " ").find(Rml::String(" ") + info.part + " ") == Rml::String::npos) {
                parts += parts.empty() ? info.part : Rml::String(" ") + info.part;
            }
            if (text.empty()) {
                text = fmt::format("{} \xC2\xB7 {}", info.gc, info.action);
            }
        };
        for (const auto& m : layout->buttons) {
            if (native_down(gamepad, mActivePort, m.nativeButton)) {
                if (const InputInfo* info = button_info(m.padButton)) {
                    add(*info);
                }
            }
        }
        const PADDeadZones* zones = PADGetDeadZones(static_cast<u32>(mActivePort));
        for (const bool left : {true, false}) {
            const int amount = axis_amount(gamepad, *layout, left ? PAD_AXIS_TRIGGER_L : PAD_AXIS_TRIGGER_R);
            if (amount > kLiveTrigger) {
                const bool clicked = zones != nullptr && zones->emulateTriggers &&
                                     amount > (left ? zones->leftTriggerActivationZone : zones->rightTriggerActivationZone);
                const InputInfo& info = input_info(clicked ? Input{false, static_cast<u16>(left ? PAD_TRIGGER_L : PAD_TRIGGER_R)}
                                                           : Input{true, static_cast<u16>(left ? PAD_AXIS_TRIGGER_L : PAD_AXIS_TRIGGER_R)});
                add(info);
            }
        }
        const std::array<std::array<u16, 4>, 2> sticks{{
            {PAD_AXIS_LEFT_X_POS, PAD_AXIS_LEFT_X_NEG, PAD_AXIS_LEFT_Y_POS, PAD_AXIS_LEFT_Y_NEG},
            {PAD_AXIS_RIGHT_X_POS, PAD_AXIS_RIGHT_X_NEG, PAD_AXIS_RIGHT_Y_POS, PAD_AXIS_RIGHT_Y_NEG},
        }};
        for (size_t s = 0; s < sticks.size(); ++s) {
            const int x = axis_amount(gamepad, *layout, sticks[s][0]) - axis_amount(gamepad, *layout, sticks[s][1]);
            const int y = axis_amount(gamepad, *layout, sticks[s][2]) - axis_amount(gamepad, *layout, sticks[s][3]);
            if (std::max(std::abs(x), std::abs(y)) <= kLiveStick) {
                continue;
            }
            const u16 dir = std::abs(x) > std::abs(y) ? (x > 0 ? sticks[s][0] : sticks[s][1])
                                                      : (y > 0 ? sticks[s][2] : sticks[s][3]);
            const InputInfo& info = input_info({true, dir});
            leans[s] = info.direction;
            add(info);
        }
    }
    const Rml::String key = parts + "|" + leans[0] + "|" + leans[1] + "|" + text;
    if (key == mLiveParts) {
        return;
    }
    mLiveParts = key;
    light_parts(mDiagram, parts, "live", "live-", leans);
    mDiagram->SetClass("live-input", !parts.empty());
    set_text_content(mLive, text);
    mLive->SetClass("shown", !text.empty());
}

// The controller's four face buttons by their printed names, with what each does in play and, for
// the two that confirm and back out, in menus.
void ControllerConfigWindow::update_face_diamond() {
    if (mDiamond == nullptr) {
        return;
    }
    const auto layout = controls::read_layout(static_cast<unsigned>(mActivePort));
    if (!layout || gamepad_for_port(mActivePort) == nullptr) {
        if (!mDiamondKey.empty()) {
            mDiamondKey.clear();
            mDiamond->SetInnerRML("");
            mDiamond->SetClass("shown", false);
        }
        return;
    }
    const MenuButtons mode = controls::menu_buttons(static_cast<unsigned>(mActivePort));
    struct Face {
        const char* cls;
        u32 native;
    };
    constexpr Face kFaces[] = {{"north", SDL_GAMEPAD_BUTTON_NORTH}, {"west", SDL_GAMEPAD_BUTTON_WEST},
        {"east", SDL_GAMEPAD_BUTTON_EAST}, {"south", SDL_GAMEPAD_BUTTON_SOUTH}};
    Rml::String rml;
    for (const Face& face : kFaces) {
        const std::string label = controls::native_button_label(mActivePort, face.native);
        const u16 play = controls::pad_button_for(*layout, face.native);
        const u16 menu = controls::menu_bit_for_native(*layout, mode, face.native);
        const InputInfo* info = button_info(play);
        Rml::String glyph = escape(label);
        bool icon = false;
        if (const char* symbol = face_icon(label)) {
            glyph = symbol;
            icon = true;
        }
        const char* menuText = menu == PAD_BUTTON_A ? "Menu: Confirm" : menu == PAD_BUTTON_B ? "Menu: Back" : "";
        rml += fmt::format(
            "<face-btn class=\"{}\"><face-label class=\"{}\">{}</face-label><face-action>{}</face-action>"
            "<face-menu>{}</face-menu></face-btn>",
            face.cls, icon ? "icon" : "", glyph, info != nullptr ? info->shortName : "\xE2\x80\x94", menuText);
    }
    if (rml == mDiamondKey) {
        return;
    }
    mDiamondKey = rml;
    mDiamond->SetInnerRML(rml);
    mDiamond->SetClass("shown", true);
}

// Tuning page: where each stick sits against its dead zone, and each trigger against its press point.
void ControllerConfigWindow::update_meters() {
    if (mPage != Page::Tuning || mStickDots[0] == nullptr) {
        return;
    }
    SDL_Gamepad* gamepad = gamepad_for_port(mActivePort);
    const PADDeadZones* zones = PADGetDeadZones(static_cast<u32>(mActivePort));
    const auto layout = controls::read_layout(static_cast<unsigned>(mActivePort));
    if (gamepad == nullptr || zones == nullptr || !layout) {
        return;
    }
    constexpr float kRadius = 38.0f; // dp, half the meter
    const std::array<std::array<u16, 4>, 2> sticks{{
        {PAD_AXIS_LEFT_X_POS, PAD_AXIS_LEFT_X_NEG, PAD_AXIS_LEFT_Y_POS, PAD_AXIS_LEFT_Y_NEG},
        {PAD_AXIS_RIGHT_X_POS, PAD_AXIS_RIGHT_X_NEG, PAD_AXIS_RIGHT_Y_POS, PAD_AXIS_RIGHT_Y_NEG},
    }};
    for (size_t s = 0; s < 2; ++s) {
        const float x = static_cast<float>(axis_amount(gamepad, *layout, sticks[s][0]) - axis_amount(gamepad, *layout, sticks[s][1])) / 32767.0f;
        const float y = static_cast<float>(axis_amount(gamepad, *layout, sticks[s][2]) - axis_amount(gamepad, *layout, sticks[s][3])) / 32767.0f;
        const u16 zone = s == 0 ? zones->stickDeadZone : zones->substickDeadZone;
        const bool inside = zones->useDeadzones && std::abs(x) * 32767.0f <= zone && std::abs(y) * 32767.0f <= zone;
        mStickDots[s]->SetProperty("transform", fmt::format("translate({:.1f}dp, {:.1f}dp)", x * kRadius, -y * kRadius));
        mStickDots[s]->SetClass("inside", inside);
        const float ring = zones->useDeadzones ? static_cast<float>(zone) / 32767.0f * kRadius * 2.0f : 0.0f;
        mStickRings[s]->SetProperty("width", fmt::format("{:.1f}dp", ring));
        mStickRings[s]->SetProperty("height", fmt::format("{:.1f}dp", ring));
        mStickRings[s]->SetProperty("margin-left", fmt::format("{:.1f}dp", -ring / 2.0f));
        mStickRings[s]->SetProperty("margin-top", fmt::format("{:.1f}dp", -ring / 2.0f));
    }
    for (size_t t = 0; t < 2; ++t) {
        if (mTriggerFills[t] == nullptr) {
            continue;
        }
        const bool left = t == 0;
        const int amount = axis_amount(gamepad, *layout, left ? PAD_AXIS_TRIGGER_L : PAD_AXIS_TRIGGER_R);
        const u16 zone = left ? zones->leftTriggerActivationZone : zones->rightTriggerActivationZone;
        mTriggerFills[t]->SetProperty("width", fmt::format("{:.1f}%", amount * 100.0 / 32767.0));
        mTriggerFills[t]->SetClass("clicked", zones->emulateTriggers && amount > zone);
        mTriggerMarks[t]->SetProperty("left", fmt::format("{:.1f}%", zone * 100.0 / 32767.0));
        mTriggerMarks[t]->SetClass("off", !zones->emulateTriggers);
    }
}

// ---- pages -------------------------------------------------------------------------------------

void ControllerConfigWindow::render_page(Pane& pane, int port, Page page) {
    pane.clear();
    mMiddleItems.clear();
    mBindingRows.clear();
    mStickDots = {};
    mStickRings = {};
    mTriggerFills = {};
    mTriggerMarks = {};
    switch (page) {
    case Page::Setup:
        render_setup(pane, port);
        break;
    case Page::Bindings:
        render_bindings(pane, port, Device::Controller);
        break;
    case Page::Keyboard:
        if (keyboard_active(port)) {
            render_bindings(pane, port, Device::Keyboard);
        } else {
            pane.add_text(fmt::format("The keyboard doesn't play for Player {}. Turn it on under Setup.", port + 1))
                ->SetClass("page-note", true);
        }
        break;
    case Page::Tuning:
        render_tuning(pane, port);
        break;
    case Page::Restore:
        pane.add_text(port == 0 ? "Buttons, sticks and triggers return to the default layout for this kind of "
                                  "controller, and Menu Buttons to Match Gameplay. The keyboard returns to WASD, "
                                  "Space, Shift and the arrow keys."
                                : "Buttons, sticks and triggers return to the default layout for this kind of "
                                  "controller, and Menu Buttons to Match Gameplay. Keyboard keys are cleared.")
            ->SetClass("page-note", true);
        break;
    }
}

void ControllerConfigWindow::render_setup(Pane& pane, int port) {
    // ---- devices
    pane.add_section(fmt::format("Player {}'s Controller", port + 1));
    auto& none = pane.add_button({
        .text = "",
        .isSelected = [port] { return !has_controller(port); },
    });
    none.root()->SetClass("device-option", true);
    none.root()->SetInnerRML("<device-name>None</device-name>");
    none.on_pressed([this, port] {
        play_sound(kSoundClick);
        cancel_capture();
        stop_rumble_test();
        PADClearPort(static_cast<u32>(port));
    });
    none.listen(Rml::EventId::Focus, [this, port](Rml::Event&) {
        set_info({.title = "No Controller",
                  .text = keyboard_active(port)
                              ? fmt::format("Player {} plays with the keyboard.", port + 1)
                              : fmt::format("Player {} has no controller, and the keyboard is off.", port + 1)});
    });
    mMiddleItems.push_back(&none);

    const u32 count = PADCount();
    for (u32 i = 0; i < count; ++i) {
        auto& button = pane.add_button({
            .text = "",
            .isSelected = [port, i] { return PADGetIndexForPort(static_cast<u32>(port)) == static_cast<s32>(i); },
        });
        button.root()->SetClass("device-option", true);
        // Name, then small tags: battery, adapter, the player using it now.
        Rml::String tags;
        if (SDL_Gamepad* gamepad = PADGetSDLGamepadForIndex(i)) {
            int level = -1;
            const SDL_PowerState power = SDL_GetGamepadPowerInfo(gamepad, &level);
            if (power != SDL_POWERSTATE_UNKNOWN && power != SDL_POWERSTATE_ERROR && power != SDL_POWERSTATE_NO_BATTERY) {
                tags += fmt::format("<device-tag><icon>&#x{};</icon>{}</device-tag>", battery_icon(power, level),
                    level >= 0 ? fmt::format("{}%", level) : Rml::String(""));
            }
            const PADControllerType type = PADGetControllerTypeForIndex(i);
            if (type == PAD_TYPE_GAMECUBE) {
                tags += "<device-tag>GameCube adapter</device-tag>";
            } else if (type == PAD_TYPE_NSO_GAMECUBE) {
                tags += "<device-tag>GameCube controller</device-tag>";
            }
        }
        const int owner = port_of_index(i);
        if (owner >= 0 && owner != port) {
            tags += fmt::format("<device-tag class=\"owner\">Player {}</device-tag>", owner + 1);
        }
        button.root()->SetInnerRML(fmt::format("<device-name>{}</device-name><device-tags>{}</device-tags>",
            escape(controller_index_name(i)), tags));
        button.on_pressed([this, port, i] {
            play_sound(kSoundClick);
            cancel_capture();
            stop_rumble_test();
            PADSetPortForIndex(i, static_cast<u32>(port));
        });
        button.listen(Rml::EventId::Focus, [this, port, i, owner](Rml::Event&) {
            set_info({.title = controller_index_name(i),
                      .text = owner >= 0 && owner != port
                                  ? fmt::format("Player {} uses it now. Picking it moves it to Player {}.", owner + 1, port + 1)
                                  : fmt::format("Use this controller for Player {}.", port + 1)});
        });
        mMiddleItems.push_back(&button);
    }
    if (count == 0) {
        pane.add_text("No controllers connected. Plug one in and it appears here.")->SetClass("page-note", true);
    }

    auto& keyboard = pane.add_child<BoolButton>(BoolButton::Props{
        .key = "Keyboard",
        .getValue = [port] { return keyboard_active(port); },
        .setValue =
            [this, port](bool on) {
                cancel_capture();
                PADSetKeyboardActive(static_cast<u32>(port), on ? TRUE : FALSE);
                if (on) {
                    // A keyboard with no keys at all gets the defaults (Player 1 only has some).
                    bool anyKey = false;
                    for (const InputInfo& info : kInputs) {
                        anyKey = anyKey || key_for(port, info.input) != PAD_KEY_INVALID;
                    }
                    if (!anyKey) {
                        launcher::apply_default_keyboard(static_cast<unsigned>(port), true);
                    }
                }
                save_now();
            },
    });
    keyboard.listen(Rml::EventId::Focus, [this, port](Rml::Event&) {
        set_info({.title = "Keyboard",
                  .text = fmt::format("Let the keyboard play for Player {}. It works alongside a controller; its "
                                      "keys are under Keyboard Keys.",
                      port + 1)});
    });
    mMiddleItems.push_back(&keyboard);

    if (!has_controller(port)) {
        return;
    }

    // ---- layout
    const unsigned uport = static_cast<unsigned>(port);
    const bool gamecube = gamecube_port(port);
    pane.add_section("Layout");
    std::vector<DropdownButton::Option> faceOptions{
        {gamecube ? "Nintendo" : "Nintendo (Default)"},
        {"Xbox / PlayStation"},
        {gamecube ? "GameCube (Default)" : "GameCube"},
        {"Custom", false},
    };
    auto& face = pane.add_child<DropdownButton>(DropdownButton::Props{
        .key = "Layout Preset",
        .options = std::move(faceOptions),
        .getValue =
            [uport] {
                const auto layout = controls::read_layout(uport);
                return layout ? static_cast<int>(controls::detect_face_preset(*layout)) : -1;
            },
        .setValue =
            [this, uport](int index) {
                if (index < 0 || index >= static_cast<int>(controls::FacePreset::Custom)) {
                    return;
                }
                cancel_capture();
                if (controls::apply_face_preset(uport, static_cast<controls::FacePreset>(index))) {
                    save_now();
                    play_sound(kSoundBindingChanged);
                }
            },
        .isModified =
            [uport] {
                const auto layout = controls::read_layout(uport);
                return layout && controls::detect_face_preset(*layout) !=
                                     controls::default_face_preset(controls::port_type(uport));
            },
    });
    face.listen(Rml::EventId::Focus, [this](Rml::Event&) {
        set_info({.title = "Layout Preset",
                  .text = "Which face button does what, by position. Nintendo: right throws, bottom whistles, top "
                          "dismisses, left switches captain. Xbox / PlayStation: bottom throws, right whistles. "
                          "GameCube: the GameCube's own arrangement.",
                  .parts = "a b x y",
                  .note = "Custom shows when your own bindings match none of these."});
    });
    mMiddleItems.push_back(&face);

    if (gamecube) {
        pane.add_text("GameCube controllers keep their own L, R and Z: the triggers click by themselves.")
            ->SetClass("page-note", true);
    } else {
        auto& shoulders = pane.add_child<DropdownButton>(DropdownButton::Props{
            .key = "Shoulders & Triggers",
            .options = {{"Triggers for L/R (Default)"}, {"Bumpers for L/R"}, {"Custom", false}},
            .getValue =
                [uport] {
                    const auto layout = controls::read_layout(uport);
                    return layout ? static_cast<int>(controls::detect_shoulder_preset(*layout)) : -1;
                },
            .setValue =
                [this, uport](int index) {
                    if (index < 0 || index >= static_cast<int>(controls::ShoulderPreset::Custom)) {
                        return;
                    }
                    cancel_capture();
                    if (controls::apply_shoulder_preset(uport, static_cast<controls::ShoulderPreset>(index))) {
                        save_now();
                        play_sound(kSoundBindingChanged);
                    }
                },
            .isModified =
                [uport] {
                    const auto layout = controls::read_layout(uport);
                    return layout && controls::detect_shoulder_preset(*layout) != controls::ShoulderPreset::Triggers;
                },
        });
        shoulders.listen(Rml::EventId::Focus, [this, port](Rml::Event&) {
            const std::string lt = controls::native_button_label(port, PAD_NATIVE_BUTTON_LEFT_TRIGGER);
            const std::string rt = controls::native_button_label(port, PAD_NATIVE_BUTTON_RIGHT_TRIGGER);
            const std::string rb = controls::native_button_label(port, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
            const std::string lb = controls::native_button_label(port, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
            set_info({.title = "Shoulders & Triggers",
                      .text = fmt::format("Triggers for L/R: {} and {} press L and R, with a light press of {} for "
                                          "the follow camera; {} is Z. Bumpers for L/R: {} and {} are L and R, and "
                                          "{} is Z.",
                          lt, rt, lt, rb, lb, rb, rt),
                      .parts = "l r z",
                      .note = "Bumpers suit controllers whose triggers have no travel, like the Switch Pro."});
        });
        mMiddleItems.push_back(&shoulders);
    }

    // Menu Buttons: by position, named with this controller's own labels.
    const std::string south = controls::native_button_label(port, SDL_GAMEPAD_BUTTON_SOUTH);
    const std::string east = controls::native_button_label(port, SDL_GAMEPAD_BUTTON_EAST);
    auto& menu = pane.add_child<DropdownButton>(DropdownButton::Props{
        .key = "Menu Buttons",
        .options = {{"Match Gameplay"}, {fmt::format("Bottom Confirms ({})", south)},
            {fmt::format("Right Confirms ({})", east)}},
        .getValue = [uport] { return static_cast<int>(controls::menu_buttons(uport)); },
        .setValue =
            [uport](int index) {
                if (index >= 0 && index <= static_cast<int>(MenuButtons::RightConfirm)) {
                    controls::set_menu_buttons(uport, static_cast<MenuButtons>(index));
                    play_sound(kSoundItemChange);
                }
            },
        .isModified = [uport] { return controls::menu_buttons(uport) != MenuButtons::Match; },
    });
    menu.listen(Rml::EventId::Focus, [this, port, south, east](Rml::Event&) {
        const std::string confirm = controls::prompt_label(controls::PromptAction::Confirm, port);
        const std::string back = controls::prompt_label(controls::PromptAction::Back, port);
        set_info({.title = "Menu Buttons",
                  .text = fmt::format("Which buttons select and back out in menus, both {}'s and the game's own. "
                                      "Match Gameplay: the buttons that throw and whistle. Bottom Confirms: {} "
                                      "selects and {} backs out. Right Confirms: {} selects and {} backs out.",
                      "Moonsprout", south, east, east, south),
                  .parts = "a b",
                  .note = fmt::format("Now: {} selects, {} backs out. Play is never changed.", confirm, back)});
    });
    mMiddleItems.push_back(&menu);

    // ---- guided setup
    pane.add_section("Quick Setup");
    auto& guide = pane.add_select_button({
        .key = "Quick Guided Setup",
        .getValue = [] { return Rml::String(fmt::format("{} steps", kGuideCount)); },
    });
    guide.on_pressed([this, port] { start_guide(port); });
    guide.listen(Rml::EventId::Focus, [this](Rml::Event&) {
        set_info({.title = "Quick Guided Setup",
                  .text = "Press each action's button in turn: Throw, Whistle, Dismiss, Switch Captain, Center "
                          "Camera, Zoom, Camera Angle and Pause. About ten seconds for any controller.",
                  .parts = "a b x y l r z start",
                  .note = "Back skips a step; Esc or a click stops the guide."});
    });
    mMiddleItems.push_back(&guide);
}

void ControllerConfigWindow::add_binding_row(Pane& pane, int port, Device device, Input input) {
    const InputInfo& info = input_info(input);
    const Rml::String sub = info.input.axis && device == Device::Controller ? Rml::String(info.hint)
                            : info.input.axis                               ? Rml::String(info.gc)
                                                                            : fmt::format("GameCube {}", info.gc);
    auto& row = pane.add_child<BindingRow>(BindingRow::Props{
        .info = &info,
        .sub = sub,
        .value = [port, device, input] { return binding_label(port, device, input); },
        .unbound = [port, device, input] { return binding_unbound(port, device, input); },
        .modified = [port, device, input] { return binding_label(port, device, input) != default_label(port, device, input); },
        .capture =
            [this, port, device, input] {
                if (!capturing(port, device, input)) {
                    return -1.0;
                }
                const double limit = mGuide ? kGuideSeconds : kCaptureSeconds;
                return 1.0 - (now_seconds() - mCapture->startedAt) / limit;
            },
        .prompt =
            [this, device, input] {
                if (mCapture && !mCapture->armed) {
                    return Rml::String("Release to start\xE2\x80\xA6");
                }
                if (device == Device::Keyboard) {
                    return Rml::String("Press a key\xE2\x80\xA6");
                }
                return Rml::String(input.axis ? "Move a stick or press\xE2\x80\xA6" : "Press or pull\xE2\x80\xA6");
            },
    });
    row.on_pressed([this, port, device, input] { begin_capture(port, device, input); });
    const auto show = [this, &info, device, port](Rml::Event&) {
        const Rml::String def = default_label(port, device, info.input);
        const std::string clear = device == Device::Keyboard
                                      ? std::string("Q")
                                      : controls::prompt_label_or(controls::PromptAction::Reset, "Y", port);
        set_info({.title = long_name(info),
                  .text = info.hint,
                  .parts = info.part,
                  .direction = info.direction,
                  .note = fmt::format("Default: {}. Confirm, then press the new input. {} clears it.", def,
                      device == Device::Keyboard ? Rml::String("Delete") : Rml::String(clear))});
    };
    row.listen(Rml::EventId::Focus, show);
    row.listen(Rml::EventId::Mouseover, show);
    mMiddleItems.push_back(&row);
    mBindingRows.push_back({&row, device, input});
}

void ControllerConfigWindow::render_bindings(Pane& pane, int port, Device device) {
    const auto rows = [&](const char* heading, std::span<const Input> inputs) {
        pane.add_section(heading);
        for (const Input input : inputs) {
            add_binding_row(pane, port, device, input);
        }
    };
    if (device == Device::Controller && !has_controller(port)) {
        pane.add_text("No controller selected.")->SetClass("page-note", true);
        return;
    }
    rows("Core Actions", kCore);
    rows("Camera", kCamera);
    rows("Pikmin & Sprays", kPikmin);
    if (device == Device::Controller) {
        pane.add_section("Sticks");
        auto& swap = pane.add_child<BoolButton>(BoolButton::Props{
            .key = "Swap Left & Right Sticks",
            .getValue =
                [port] {
                    const auto layout = controls::read_layout(static_cast<unsigned>(port));
                    return layout && controls::sticks_swapped(*layout);
                },
            .setValue =
                [this, port](bool) {
                    cancel_capture();
                    if (auto layout = controls::read_layout(static_cast<unsigned>(port))) {
                        controls::swap_sticks(*layout);
                        controls::write_layout(static_cast<unsigned>(port), *layout);
                        save_now();
                        play_sound(kSoundBindingChanged);
                    }
                },
        });
        swap.listen(Rml::EventId::Focus, [this](Rml::Event&) {
            set_info({.title = "Swap Left & Right Sticks",
                      .text = "Move your captain with the right stick and steer your Pikmin with the left one.",
                      .parts = "stick cstick"});
        });
        mMiddleItems.push_back(&swap);
        rows("Control Stick: Move", kControlStick);
        rows("C-Stick: Steer Pikmin", kCStick);
        pane.add_text("L and R take a button or a trigger pull. Pulling a trigger presses L or R past its press "
                      "point (under Tuning) and keeps the light press for the follow camera.")
            ->SetClass("page-note", true);
        return;
    }
    rows("Light Press L and R", kAnalogTriggers);
    rows("Control Stick: Move", kControlStick);
    rows("C-Stick: Steer Pikmin", kCStick);
    pane.add_text("F1, F11, Esc, Delete and Backspace keep their own jobs and can't be bound.")
        ->SetClass("page-note", true);
}

void ControllerConfigWindow::render_tuning(Pane& pane, int port) {
    const u32 p = static_cast<u32>(port);
    if (PADGetDeadZones(p) == nullptr) {
        pane.add_text("No controller selected.")->SetClass("page-note", true);
        return;
    }

    // ---- dead zones
    pane.add_section("Stick Dead Zones");
    Rml::Element* sticks = pane.add_text("");
    sticks->SetClass("meters", true);
    sticks->SetInnerRML(R"RML(
<stick-meter><meter-ring id="ring-0" /><stick-dot id="dot-0" /><meter-label>Control Stick</meter-label></stick-meter>
<stick-meter class="cstick"><meter-ring id="ring-1" /><stick-dot id="dot-1" /><meter-label>C-Stick</meter-label></stick-meter>
)RML");
    for (int i = 0; i < 2; ++i) {
        mStickDots[i] = sticks->GetElementById(fmt::format("dot-{}", i));
        mStickRings[i] = sticks->GetElementById(fmt::format("ring-{}", i));
    }
    auto& use = pane.add_child<BoolButton>(BoolButton::Props{
        .key = "Use Dead Zones",
        .getValue =
            [p] {
                const PADDeadZones* zones = PADGetDeadZones(p);
                return zones != nullptr && zones->useDeadzones;
            },
        .setValue =
            [this, p](bool on) {
                if (PADDeadZones* zones = PADGetDeadZones(p)) {
                    zones->useDeadzones = on;
                    mark_dirty();
                }
            },
    });
    use.listen(Rml::EventId::Focus, [this](Rml::Event&) {
        set_info({.title = "Dead Zones",
                  .text = "Ignore stick movement close to the centre. Turn off only for a perfectly centred stick.",
                  .parts = "stick cstick",
                  .note = "The circles show each stick: the dot turns grey inside the dead zone."});
    });
    mMiddleItems.push_back(&use);
    for (const bool main : {true, false}) {
        auto& zone = pane.add_child<NumberButton>(NumberButton::Props{
            .key = main ? "Control Stick" : "C-Stick",
            .getValue =
                [p, main] {
                    const PADDeadZones* zones = PADGetDeadZones(p);
                    return zones == nullptr ? 0 : raw_to_percent(main ? zones->stickDeadZone : zones->substickDeadZone);
                },
            .setValue =
                [this, p, main](int value) {
                    if (PADDeadZones* zones = PADGetDeadZones(p)) {
                        (main ? zones->stickDeadZone : zones->substickDeadZone) = percent_to_raw(value);
                        mark_dirty();
                    }
                },
            .isDisabled =
                [p] {
                    const PADDeadZones* zones = PADGetDeadZones(p);
                    return zones == nullptr || !zones->useDeadzones;
                },
            .min = 0,
            .max = 100,
            .step = 1,
            .suffix = "%",
        });
        zone.listen(Rml::EventId::Focus, [this, main](Rml::Event&) {
            set_info({.title = main ? "Control Stick Dead Zone" : "C-Stick Dead Zone",
                      .text = main ? "Raise it if your captain walks on his own; lower it if small moves are ignored."
                                   : "Raise it if your Pikmin drift on their own.",
                      .parts = main ? "stick" : "cstick"});
        });
        mMiddleItems.push_back(&zone);
    }

    // ---- triggers
    pane.add_section("Trigger Press Points");
    if (PADIsGCAdapter(p) || gamecube_port(port)) {
        pane.add_text("GameCube triggers click by themselves at the end of their travel.")->SetClass("page-note", true);
    } else {
        Rml::Element* triggers = pane.add_text("");
        triggers->SetClass("meters", true);
        triggers->SetInnerRML(R"RML(
<trigger-meter><meter-label>L</meter-label><trigger-bar><trigger-fill id="fill-0" /><trigger-mark id="mark-0" /></trigger-bar></trigger-meter>
<trigger-meter><meter-label>R</meter-label><trigger-bar><trigger-fill id="fill-1" /><trigger-mark id="mark-1" /></trigger-bar></trigger-meter>
)RML");
        for (int i = 0; i < 2; ++i) {
            mTriggerFills[i] = triggers->GetElementById(fmt::format("fill-{}", i));
            mTriggerMarks[i] = triggers->GetElementById(fmt::format("mark-{}", i));
        }
        auto& emulate = pane.add_child<BoolButton>(BoolButton::Props{
            .key = "Press L and R from the Triggers",
            .getValue =
                [p] {
                    const PADDeadZones* zones = PADGetDeadZones(p);
                    return zones != nullptr && zones->emulateTriggers;
                },
            .setValue =
                [this, p](bool on) {
                    if (PADDeadZones* zones = PADGetDeadZones(p)) {
                        zones->emulateTriggers = on;
                        mark_dirty();
                    }
                },
        });
        emulate.listen(Rml::EventId::Focus, [this](Rml::Event&) {
            set_info({.title = "Trigger Clicks",
                      .text = "A GameCube trigger clicks at the end of its travel. Most controllers have no click, so "
                              "pulling the trigger past the press point presses L or R.",
                      .parts = "l r",
                      .note = "The bars show each trigger; the line is its press point."});
        });
        mMiddleItems.push_back(&emulate);
        for (const bool left : {true, false}) {
            auto& threshold = pane.add_child<NumberButton>(NumberButton::Props{
                .key = left ? "L Press Point" : "R Press Point",
                .getValue =
                    [p, left] {
                        const PADDeadZones* zones = PADGetDeadZones(p);
                        return zones == nullptr ? 0
                                                : raw_to_percent(left ? zones->leftTriggerActivationZone
                                                                      : zones->rightTriggerActivationZone);
                    },
                .setValue =
                    [this, p, left](int value) {
                        if (PADDeadZones* zones = PADGetDeadZones(p)) {
                            (left ? zones->leftTriggerActivationZone : zones->rightTriggerActivationZone) =
                                percent_to_raw(value);
                            mark_dirty();
                        }
                    },
                .isDisabled =
                    [p] {
                        const PADDeadZones* zones = PADGetDeadZones(p);
                        return zones == nullptr || !zones->emulateTriggers;
                    },
                .min = 5,
                .max = 100,
                .step = 5,
                .suffix = "%",
            });
            threshold.listen(Rml::EventId::Focus, [this, left](Rml::Event&) {
                set_info({.title = left ? "L Press Point" : "R Press Point",
                          .text = left ? "How far L travels before it clicks. Below it, a light press makes the "
                                         "camera follow your captain."
                                       : "How far R travels before it clicks (zoom).",
                          .parts = left ? "l" : "r"});
            });
            mMiddleItems.push_back(&threshold);
        }
    }

    // ---- rumble
    pane.add_section("Rumble");
    auto& rumble = pane.add_child<BoolButton>(BoolButton::Props{
        .key = "Rumble",
        .getValue = [] { return settings().input.rumble.get(); },
        .setValue = [](bool on) { settings().input.rumble.set(on); },
        .isDisabled = [] { return settings().input.rumble.locked(); },
    });
    rumble.listen(Rml::EventId::Focus, [this](Rml::Event&) {
        set_info({.title = "Rumble",
                  .text = "Controller vibration in the game, for every player. The same option as Settings > Input "
                          "and the game's own Options screen."});
    });
    mMiddleItems.push_back(&rumble);
    auto& test = pane.add_select_button({
        .key = "Test Rumble",
        .getValue = [this, port] { return mRumblePort == port ? Rml::String("Rumbling\xE2\x80\xA6") : Rml::String("Start"); },
    });
    test.on_pressed([this, port] {
        play_sound(kSoundItemChange);
        start_rumble_test(port);
    });
    test.listen(Rml::EventId::Focus, [this](Rml::Event&) {
        set_info({.title = "Test Rumble", .text = "Vibrates the controller for a second at the strengths below."});
    });
    mMiddleItems.push_back(&test);

    if (PADSupportsRumbleIntensity(p)) {
        for (const bool low : {true, false}) {
            auto& strength = pane.add_child<NumberButton>(NumberButton::Props{
                .key = low ? "Low-Frequency Strength" : "High-Frequency Strength",
                .getValue =
                    [p, low] {
                        u16 lo = 0;
                        u16 hi = 0;
                        PADGetRumbleIntensity(p, &lo, &hi);
                        return raw_to_percent(low ? lo : hi);
                    },
                .setValue =
                    [this, p, low](int value) {
                        u16 lo = 0;
                        u16 hi = 0;
                        PADGetRumbleIntensity(p, &lo, &hi);
                        (low ? lo : hi) = percent_to_raw(value);
                        PADSetRumbleIntensity(p, lo, hi);
                        mark_dirty();
                    },
                .min = 0,
                .max = 100,
                .step = 5,
                .suffix = "%",
            });
            strength.listen(Rml::EventId::Focus, [this, low](Rml::Event&) {
                set_info({.title = low ? "Low-Frequency Strength" : "High-Frequency Strength",
                          .text = low ? "The heavy motor: deep rumbles." : "The light motor: buzzes and taps."});
            });
            mMiddleItems.push_back(&strength);
        }
    } else if (PADIsGCAdapter(p)) {
        pane.add_text("GameCube controllers rumble at one fixed strength.")->SetClass("page-note", true);
    } else {
        pane.add_text("This controller reports no adjustable rumble.")->SetClass("page-note", true);
    }
    if (PADCanForceDeviceRumble(p)) {
        auto& device = pane.add_child<BoolButton>(BoolButton::Props{
            .key = "Use the Device's Own Rumble",
            .getValue = [p] { return PADGetForceDeviceRumble(p) != FALSE; },
            .setValue =
                [this, p](bool on) {
                    PADSetForceDeviceRumble(p, on ? TRUE : FALSE);
                    mark_dirty();
                },
        });
        device.listen(Rml::EventId::Focus, [this](Rml::Event&) {
            set_info({.title = "Device Rumble",
                      .text = "Vibrate the device this controller is built into (a handheld PC, for example) "
                              "instead of the controller."});
        });
        mMiddleItems.push_back(&device);
    }
}

// ---- press-to-bind -----------------------------------------------------------------------------

bool ControllerConfigWindow::capturing(int port, Device device, Input input) const {
    return mCapture && mCapture->port == port && mCapture->device == device && mCapture->input == input;
}

void ControllerConfigWindow::begin_capture(int port, Device device, Input input) {
    if (capturing(port, device, input)) {
        return;
    }
    play_sound(kSoundClick);
    mCapture = Capture{.port = port, .device = device, .input = input, .startedAt = now_seconds()};
    refresh_info();
}

void ControllerConfigWindow::poll_capture() {
    if (mSuppressUntilNeutral && keyboard_neutral() && (mSuppressPort < 0 || controller_neutral(mSuppressPort))) {
        mSuppressUntilNeutral = false;
        mSuppressPort = -1;
    }
    if (!mCapture) {
        return;
    }
    Capture& capture = *mCapture;
    const double limit = mGuide ? kGuideSeconds : kCaptureSeconds;
    const bool expired = now_seconds() - capture.startedAt >= limit;
    // The device the capture listens to must still be there.
    if ((capture.device == Device::Controller && !has_controller(capture.port)) ||
        (capture.device == Device::Keyboard && !keyboard_active(capture.port)))
    {
        if (mGuide) {
            stop_guide(false);
        } else {
            cancel_capture();
        }
        return;
    }
    if (expired) {
        if (mGuide) {
            end_capture(false);
            advance_guide(false); // a step left alone is skipped
        } else {
            cancel_capture();
        }
        return;
    }
    if (!capture.armed) {
        // Wait for the confirm press (key, button or click) that opened the capture to end.
        if (keyboard_neutral() && (capture.device == Device::Keyboard || controller_neutral(capture.port))) {
            capture.armed = true;
            refresh_info();
        }
        return;
    }
    if (key_down(SDL_SCANCODE_ESCAPE)) {
        if (mGuide) {
            stop_guide(false);
        } else {
            cancel_capture();
        }
        return;
    }
    if (key_down(SDL_SCANCODE_DELETE) || key_down(SDL_SCANCODE_BACKSPACE)) {
        clear_capture_binding();
        return;
    }
    if (capture.device == Device::Keyboard) {
        if (const s32 key = pressed_key(); key != PAD_KEY_INVALID) {
            commit_capture(BindingSource{.key = key});
        }
        return;
    }
    SDL_Gamepad* gamepad = gamepad_for_port(capture.port);
    // Back (View, Share, Create, Minus) is never bound: it cancels, or skips a guided step.
    if (gamepad != nullptr && SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_BACK)) {
        if (mGuide) {
            end_capture(false);
            advance_guide(false);
        } else {
            cancel_capture();
        }
        return;
    }
    if (is_shoulder(capture.input)) {
        if (const s32 button = pressed_button(gamepad); button >= 0) {
            commit_shoulder(false, button);
        } else if (const s32 trigger = pulled_trigger(gamepad); trigger >= 0) {
            commit_shoulder(true, trigger);
        }
        return;
    }
    if (capture.input.axis) {
        if (const auto axis = pulled_axis(gamepad)) {
            commit_capture(BindingSource{.axis = axis->first, .sign = axis->second});
            return;
        }
    }
    if (const s32 button = pressed_button(gamepad); button >= 0) {
        commit_capture(BindingSource{.button = button});
    } else if (const s32 trigger = pulled_trigger(gamepad); trigger >= 0 && !capture.input.axis) {
        // A trigger on a button row is read as a button past its press point (Z on RT).
        commit_capture(BindingSource{.button = static_cast<s32>(trigger == SDL_GAMEPAD_AXIS_LEFT_TRIGGER
                                                                    ? PAD_NATIVE_BUTTON_LEFT_TRIGGER
                                                                    : PAD_NATIVE_BUTTON_RIGHT_TRIGGER)});
    }
}

void ControllerConfigWindow::commit_capture(const BindingSource& source) {
    const Capture capture = *mCapture;
    const BindingSource old = source_of(capture.port, capture.device, capture.input);
    if (source == old) {
        end_capture(false);
        if (mGuide) {
            advance_guide(true);
        }
        return;
    }
    const std::optional<Input> conflict = find_conflict(capture.port, capture.device, capture.input, source);
    set_source(capture.port, capture.device, capture.input, source);
    Rml::String message;
    if (conflict) {
        // The other row takes this row's old input, so nothing is lost; if it can't hold it (or
        // there was none), it ends up unbound and says so.
        const bool swapped = old.bound() && set_source(capture.port, capture.device, *conflict, old);
        if (!swapped) {
            set_source(capture.port, capture.device, *conflict, BindingSource{});
        }
        const InputInfo& other = input_info(*conflict);
        message = swapped ? fmt::format("Swapped with {}.", long_name(other))
                          : fmt::format("{} is now unbound.", long_name(other));
    }
    // A trigger taken as a button stops feeding L or R, which would press with it.
    if (capture.device == Device::Controller &&
        (source.button == static_cast<s32>(PAD_NATIVE_BUTTON_LEFT_TRIGGER) ||
            source.button == static_cast<s32>(PAD_NATIVE_BUTTON_RIGHT_TRIGGER)))
    {
        const s32 axis = source.button == static_cast<s32>(PAD_NATIVE_BUTTON_LEFT_TRIGGER) ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER
                                                                                         : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
        for (const bool left : {true, false}) {
            PADAxisMapping* m = axis_mapping(capture.port, left ? PAD_AXIS_TRIGGER_L : PAD_AXIS_TRIGGER_R);
            if (m != nullptr && m->nativeAxis.nativeAxis == axis) {
                m->nativeAxis = {-1, AXIS_SIGN_POSITIVE};
                const InputInfo& lr = input_info({false, static_cast<u16>(left ? PAD_TRIGGER_L : PAD_TRIGGER_R)});
                if (binding_unbound(capture.port, capture.device, lr.input)) {
                    message = fmt::format("{} is now unbound.", long_name(lr));
                }
            }
        }
    }
    if (!message.empty()) {
        show_notice(message); // said once, in the info column beside the row
    }
    end_capture(true);
    if (mGuide) {
        advance_guide(true);
    }
}

// L or R: a digital button, or an analog trigger that presses it past the press point.
void ControllerConfigWindow::commit_shoulder(bool trigger, s32 native) {
    const Capture capture = *mCapture;
    auto layout = controls::read_layout(static_cast<unsigned>(capture.port));
    if (!layout) {
        cancel_capture();
        return;
    }
    controls::ShoulderSource source;
    if (trigger) {
        source.kind = controls::ShoulderSource::Kind::Trigger;
        source.axis = native;
    } else {
        source.button = static_cast<u32>(native);
    }
    const bool left = capture.input.id == PAD_TRIGGER_L;
    const controls::ShoulderBindResult result = controls::bind_shoulder(*layout, left, source);
    if (result.changed) {
        controls::write_layout(static_cast<unsigned>(capture.port), *layout);
        Rml::String other;
        if (result.displacedButton != 0) {
            if (const InputInfo* info = button_info(result.displacedButton)) {
                other = long_name(*info);
            }
        } else if (result.displacedAxis >= 0) {
            other = long_name(input_info({false, static_cast<u16>(result.displacedAxis == PAD_AXIS_TRIGGER_L ? PAD_TRIGGER_L : PAD_TRIGGER_R)}));
        }
        if (!other.empty()) {
            show_notice(result.displacedUnbound ? fmt::format("{} is now unbound.", other)
                                                : fmt::format("Swapped with {}.", other));
        }
    }
    end_capture(result.changed);
    if (mGuide) {
        advance_guide(true);
    }
}

void ControllerConfigWindow::clear_capture_binding() {
    const Capture capture = *mCapture;
    const bool changed = source_of(capture.port, capture.device, capture.input).bound() ||
                         !binding_unbound(capture.port, capture.device, capture.input);
    clear_binding(capture.port, capture.device, capture.input);
    end_capture(changed);
    if (mGuide) {
        advance_guide(false);
    }
}

// The reset key on a binding row unbinds it, so a controller alone can clear a row.
bool ControllerConfigWindow::clear_focused_row(Rml::Element* target) {
    if (target == nullptr || mCapture) {
        return false;
    }
    for (const RowTarget& row : mBindingRows) {
        if (!row.row->contains(target)) {
            continue;
        }
        if (!binding_unbound(mActivePort, row.device, row.input)) {
            clear_binding(mActivePort, row.device, row.input);
            save_now();
            play_sound(kSoundBindingChanged);
            show_notice(fmt::format("{} is now unbound.", long_name(input_info(row.input))));
        }
        return true;
    }
    return false;
}

void ControllerConfigWindow::end_capture(bool changed) {
    const int port = mCapture ? mCapture->port : -1;
    const bool keyboard = mCapture && mCapture->device == Device::Keyboard;
    mCapture.reset();
    // The input that finished the capture is still held: keep it away from navigation.
    mSuppressUntilNeutral = true;
    mSuppressPort = keyboard ? -1 : port;
    if (changed) {
        save_now();
        play_sound(kSoundBindingChanged);
    }
    refresh_info();
}

void ControllerConfigWindow::cancel_capture() {
    if (!mCapture) {
        return;
    }
    mGuide.reset();
    end_capture(false);
    play_sound(kSoundMenuClose);
}

// ---- guided setup ------------------------------------------------------------------------------

void ControllerConfigWindow::start_guide(int port) {
    if (!has_controller(port)) {
        play_sound(kSoundWarning);
        show_notice("Pick a controller first.");
        return;
    }
    cancel_capture();
    mGuide = Guide{.port = port};
    begin_capture(port, Device::Controller, kGuideSteps[0]);
}

void ControllerConfigWindow::advance_guide(bool bound) {
    if (!mGuide) {
        return;
    }
    if (bound) {
        ++mGuide->bound;
    }
    if (++mGuide->step >= kGuideCount) {
        stop_guide(true);
        return;
    }
    const int port = mGuide->port;
    mCapture = Capture{.port = port, .device = Device::Controller, .input = kGuideSteps[mGuide->step],
        .startedAt = now_seconds()};
    refresh_info();
}

void ControllerConfigWindow::stop_guide(bool finished) {
    if (!mGuide) {
        return;
    }
    const int bound = mGuide->bound;
    mGuide.reset();
    if (mCapture) {
        end_capture(false);
    }
    play_sound(finished ? kSoundBindingChanged : kSoundMenuClose);
    show_notice(finished ? fmt::format("Guided setup done: {} of {} actions set.", bound, kGuideCount)
                         : Rml::String("Guided setup stopped. What you set so far is kept."));
    save_now();
}

// ---- actions -----------------------------------------------------------------------------------

void ControllerConfigWindow::restore_defaults(int port) {
    cancel_capture();
    controls::restore_default_layout(static_cast<unsigned>(port));
    controls::set_menu_buttons(static_cast<unsigned>(port), MenuButtons::Match);
    if (keyboard_active(port) || port == 0) {
        launcher::apply_default_keyboard(static_cast<unsigned>(port), true);
    }
    save_now();
    play_sound(kSoundBindingChanged);
    show_notice(fmt::format("Player {}'s controls are back to their defaults.", port + 1));
}

void ControllerConfigWindow::start_rumble_test(int port) {
    stop_rumble_test();
    PADControlMotor(static_cast<u32>(port), PAD_MOTOR_RUMBLE);
    mRumblePort = port;
    mRumbleUntil = now_seconds() + kRumbleSeconds;
    if (mDiagram != nullptr) {
        mDiagram->SetClass("rumbling", true);
    }
}

void ControllerConfigWindow::stop_rumble_test() {
    if (mRumblePort < 0) {
        return;
    }
    PADControlMotor(static_cast<u32>(mRumblePort), PAD_MOTOR_STOP_HARD);
    mRumblePort = -1;
    if (mDiagram != nullptr) {
        mDiagram->SetClass("rumbling", false);
    }
}

void ControllerConfigWindow::mark_dirty() {
    mSaveAt = now_seconds() + kSaveDelay;
}

void ControllerConfigWindow::save_now() {
    mSaveAt = 0.0;
    PADSerializeMappings(); // every controller's file plus keyboard_bindings.dat
}

void open_controller_config(int port) {
    pop_to_or_push<ControllerConfigWindow>([port](ControllerConfigWindow& window) { window.set_active_tab(port); }, port);
}

} // namespace mppm::ui
