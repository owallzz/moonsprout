#pragma once
// Controller layouts (docs/launcher/SETTINGS.md 8): the single source of truth for Moonsprout's
// controller defaults, the built-in layout presets, the per-player Menu Buttons remap and the
// button names shown in prompts.
//
// Two halves:
//   - pure: tables and functions on plain mapping arrays (no SDL device, no Aurora state, no
//     settings). controller_layout.cpp; tests/controller_layout_test.cpp covers it.
//   - host: the same applied to a connected controller through Aurora's PAD API, the settings and
//     SDL's button labels. controller_layout_host.cpp.
//
// Presets are never stored: the Setup page detects them from the controller's current bindings, so
// a saved .controller file that matches one reads as it, and anything else reads as Custom.

#include "mppm/menu_buttons.hpp"

#include <dolphin/pad.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace mppm::controls {

// ---- presets ------------------------------------------------------------------------------------

enum class FacePreset : uint8_t {
    Nintendo,        // East=A, South=B, North=X, West=Y (the default)
    XboxPlayStation, // South=A, East=B, West=X, North=Y
    GameCube,        // South=A, West=B, East=X, North=Y (1:1 on GameCube adapters and NSO GameCube)
    Custom,          // the face buttons match none of the above
};

enum class ShoulderPreset : uint8_t {
    Triggers, // LT/RT press L/R (analog, click past the press point); RB is Z (the default)
    Bumpers,  // LB/RB are digital L/R; RT is Z; the analog trigger axes are unbound
    Custom,
};

const char* face_preset_name(FacePreset preset);
const char* shoulder_preset_name(ShoulderPreset preset);

// One controller's bindings as Aurora keeps them.
struct PadLayout {
    std::array<PADButtonMapping, PAD_BUTTON_COUNT> buttons{};
    std::array<PADAxisMapping, PAD_AXIS_COUNT> axes{};
    bool emulateTriggers = true;
};

// Real GameCube hardware (an adapter port, or the NSO GameCube controller): keeps its native 1:1
// layout and analog L/R with a physical click.
bool is_gamecube_type(PADControllerType type);

// The standard axes: sticks with SDL's y inverted, both triggers positive.
std::array<PADAxisMapping, PAD_AXIS_COUNT> default_axes();

// Moonsprout's default for a controller type: the Nintendo face layout with Triggers for L/R on
// every standard pad, Aurora's native layout on GameCube hardware.
PadLayout default_layout(PADControllerType type);
// The same as PADSetDefaultMapping takes it.
PADDefaultMapping default_mapping(PADControllerType type);
// The preset a type starts on.
FacePreset default_face_preset(PADControllerType type);

void apply_face_preset(PadLayout& layout, FacePreset preset);
void apply_shoulder_preset(PadLayout& layout, ShoulderPreset preset);
FacePreset detect_face_preset(const PadLayout& layout);
ShoulderPreset detect_shoulder_preset(const PadLayout& layout);

// The native button (SDL_GamepadButton, a PAD_NATIVE_BUTTON_*_TRIGGER, or PAD_NATIVE_BUTTON_INVALID)
// bound to a GameCube button bit.
uint32_t native_for(const PadLayout& layout, uint16_t padButton);
// The GameCube button bit a native button produces (0 when none).
uint16_t pad_button_for(const PadLayout& layout, uint32_t native);

// Whether the Control Stick reads the right physical stick and the C-Stick the left one.
bool sticks_swapped(const PadLayout& layout);
// Exchanges what the Control Stick and the C-Stick read (all eight directions).
void swap_sticks(PadLayout& layout);

// ---- unified L and R binding --------------------------------------------------------------------

// What a capture on the L or R row received.
struct ShoulderSource {
    enum class Kind : uint8_t { Button, Trigger } kind = Kind::Button;
    uint32_t button = PAD_NATIVE_BUTTON_INVALID; // Kind::Button: an SDL_GamepadButton
    int32_t axis = -1;                           // Kind::Trigger: SDL_GAMEPAD_AXIS_LEFT/RIGHT_TRIGGER
};

// Result of bind_shoulder: the other GameCube input that gave the source up, if any.
struct ShoulderBindResult {
    bool changed = false;
    uint16_t displacedButton = 0; // a PAD_* button bit that took L/R's old input (or was unbound)
    int displacedAxis = -1;       // a PAD_AXIS_* that took L/R's old trigger (or was unbound)
    bool displacedUnbound = false;
};

// Binds GameCube L (`left`) or R to a digital button or an analog trigger.
//   Trigger: the PAD_AXIS_TRIGGER_* of that side reads the trigger, the digital L/R slot is cleared
//            so Aurora presses L/R past the press point, and emulateTriggers is switched on. A button
//            row holding that trigger as a digital button (Z on RT) swaps with L/R's old button.
//   Button:  the digital slot takes it; a row already on that button takes L/R's old one.
ShoulderBindResult bind_shoulder(PadLayout& layout, bool left, const ShoulderSource& source);

// ---- menu buttons -------------------------------------------------------------------------------

// `buttons` (PAD_* bits produced by `layout`) as menus should see them under `mode`: the bit the
// chosen confirm button produces becomes PAD_BUTTON_A, the back button's PAD_BUTTON_B, and the bits
// they displace move to the buttons that had A and B, so it is a bijection and no bit is lost.
// Match, a layout without both face buttons, and a null layout leave `buttons` unchanged.
uint16_t remap_menu_buttons(uint16_t buttons, MenuButtons mode, const PadLayout* layout);

// The face buttons as menus read them: for a native button, the bit a menu sees from it.
uint16_t menu_bit_for_native(const PadLayout& layout, MenuButtons mode, uint32_t native);

// Held-button edge suppression across field <-> menu switches (one per port). A bit that the same
// held buttons did not give a frame ago would read as a new press after the layout switch (B held
// to close the pause menu turning into another GameCube button as play resumes); it is held back
// until released.
struct MenuEdgeState {
    bool menu = false;
    uint16_t heldBack = 0;
};
// One frame: `raw` is the gameplay bits, `mapped` = remap_menu_buttons(raw), `menu` whether a menu
// is on screen. Returns the bits the game should see.
uint16_t menu_edge_step(MenuEdgeState& state, uint16_t raw, uint16_t mapped, bool menu);
// A port with no controller this frame: remembers the layout, drops held-back bits.
void menu_edge_reset(MenuEdgeState& state, bool menu);

// ---- host side (controller_layout_host.cpp) -----------------------------------------------------

// Registers the defaults with Aurora (PADSetDefaultMapping for every standard type; GameCube types
// keep Aurora's). Must run before the first PADInit; launcher::preinit calls it. Idempotent.
void register_defaults();

// The connected controller's type on `port`, NSO GameCube included; PAD_TYPE_UNKNOWN without one.
PADControllerType port_type(unsigned port);
// Reads / writes `port`'s bindings (and emulateTriggers). Write does not save to disk.
std::optional<PadLayout> read_layout(unsigned port);
void write_layout(unsigned port, const PadLayout& layout);

// Applies a preset to `port`'s controller. Returns false without a controller.
bool apply_face_preset(unsigned port, FacePreset preset);
bool apply_shoulder_preset(unsigned port, ShoulderPreset preset);
// Puts `port`'s controller back to default_layout (buttons, axes, emulateTriggers).
void restore_default_layout(unsigned port);

// The per-player Menu Buttons setting.
MenuButtons menu_buttons(unsigned port);
void set_menu_buttons(unsigned port, MenuButtons mode);
// `buttons` from `port` as menus see them (Match, keyboard-only and empty ports: unchanged).
uint16_t remap_menu_buttons(unsigned port, uint16_t buttons);

// Prompts: the printed name of the button that does it, on `port`'s controller (or the first
// connected controller when the port has none, read as unassigned). Empty without a controller.
enum class PromptAction : uint8_t { Confirm, Back, Reset, Menu };
std::string prompt_label(PromptAction action, int port = 0);
// prompt_label, or `fallback` when no controller is connected.
std::string prompt_label_or(PromptAction action, const char* fallback, int port = 0);
// The printed name of a native button on the controller of `port` ("A", "Cross", "LB", "ZR"...).
std::string native_button_label(int port, uint32_t native);
// "Switch Pro · Nintendo", "Xbox · Xbox / PlayStation", "Keyboard", "None": the Configure
// Controllers summary for a player.
std::string summary(unsigned port);

} // namespace mppm::controls
