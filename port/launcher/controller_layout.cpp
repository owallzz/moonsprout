// Controller layouts, the pure half (mppm/controller_layout.hpp): tables and plain-array logic, no
// SDL device, Aurora state or settings, so tests/controller_layout_test.cpp can run it disc-free.
#include "mppm/controller_layout.hpp"

#include <SDL3/SDL_gamepad.h>

#include <algorithm>
#include <utility>

namespace mppm::controls {
namespace {

constexpr uint16_t kFaceBits = PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_Y;

// The order Aurora's own default tables use (pad.cpp), kept so saved files read the same way.
constexpr uint16_t kButtonOrder[PAD_BUTTON_COUNT] = {
    PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_X, PAD_BUTTON_Y, PAD_BUTTON_START, PAD_TRIGGER_Z,
    PAD_TRIGGER_L, PAD_TRIGGER_R, PAD_BUTTON_UP, PAD_BUTTON_DOWN, PAD_BUTTON_LEFT, PAD_BUTTON_RIGHT,
};

struct FaceTable {
    uint32_t a, b, x, y; // native buttons for GameCube A, B, X, Y
};
constexpr FaceTable kNintendo{SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_WEST};
constexpr FaceTable kXbox{SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_NORTH};
constexpr FaceTable kGameCube{SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_NORTH};

const FaceTable* face_table(FacePreset preset) {
    switch (preset) {
    case FacePreset::Nintendo:
        return &kNintendo;
    case FacePreset::XboxPlayStation:
        return &kXbox;
    case FacePreset::GameCube:
        return &kGameCube;
    default:
        return nullptr;
    }
}

PADButtonMapping* slot(PadLayout& layout, uint16_t padButton) {
    for (auto& m : layout.buttons) {
        if (m.padButton == padButton) {
            return &m;
        }
    }
    return nullptr;
}

PADAxisMapping* axis_slot(PadLayout& layout, uint16_t padAxis) {
    for (auto& m : layout.axes) {
        if (m.padAxis == padAxis) {
            return &m;
        }
    }
    return nullptr;
}

const PADAxisMapping* axis_slot(const PadLayout& layout, uint16_t padAxis) {
    return axis_slot(const_cast<PadLayout&>(layout), padAxis);
}

void set_native(PadLayout& layout, uint16_t padButton, uint32_t native) {
    if (PADButtonMapping* m = slot(layout, padButton)) {
        m->nativeButton = native;
    }
}

bool axis_is(const PADAxisMapping* m, int32_t axis, PADAxisSign sign) {
    return m != nullptr && m->nativeAxis.nativeAxis == axis && m->nativeAxis.sign == sign;
}

bool axis_unbound(const PADAxisMapping* m) {
    return m != nullptr && m->nativeAxis.nativeAxis < 0 && m->nativeButton < 0;
}

// Swaps single bits `a` and `b` in `buttons`.
uint16_t swap_bits(uint16_t buttons, uint16_t a, uint16_t b) {
    if (a == b) {
        return buttons;
    }
    const bool hasA = (buttons & a) != 0;
    const bool hasB = (buttons & b) != 0;
    buttons = static_cast<uint16_t>(buttons & ~(a | b));
    return static_cast<uint16_t>(buttons | (hasA ? b : 0) | (hasB ? a : 0));
}

// The face bit a native button gives, or 0 when it gives none (or a non-face bit).
uint16_t face_bit(const PadLayout& layout, uint32_t native) {
    const uint16_t bit = pad_button_for(layout, native);
    return (bit & kFaceBits) == bit ? bit : 0;
}

} // namespace

const char* face_preset_name(FacePreset preset) {
    switch (preset) {
    case FacePreset::Nintendo:
        return "Nintendo";
    case FacePreset::XboxPlayStation:
        return "Xbox / PlayStation";
    case FacePreset::GameCube:
        return "GameCube";
    default:
        return "Custom";
    }
}

const char* shoulder_preset_name(ShoulderPreset preset) {
    switch (preset) {
    case ShoulderPreset::Triggers:
        return "Triggers for L/R";
    case ShoulderPreset::Bumpers:
        return "Bumpers for L/R";
    default:
        return "Custom";
    }
}

bool is_gamecube_type(PADControllerType type) {
    return type == PAD_TYPE_GAMECUBE || type == PAD_TYPE_NSO_GAMECUBE;
}

std::array<PADAxisMapping, PAD_AXIS_COUNT> default_axes() {
    constexpr int32_t none = -1;
    return {{
        {{SDL_GAMEPAD_AXIS_LEFTX, AXIS_SIGN_POSITIVE}, none, PAD_AXIS_LEFT_X_POS},
        {{SDL_GAMEPAD_AXIS_LEFTX, AXIS_SIGN_NEGATIVE}, none, PAD_AXIS_LEFT_X_NEG},
        // SDL's y axes point down, the GameCube's up.
        {{SDL_GAMEPAD_AXIS_LEFTY, AXIS_SIGN_NEGATIVE}, none, PAD_AXIS_LEFT_Y_POS},
        {{SDL_GAMEPAD_AXIS_LEFTY, AXIS_SIGN_POSITIVE}, none, PAD_AXIS_LEFT_Y_NEG},
        {{SDL_GAMEPAD_AXIS_RIGHTX, AXIS_SIGN_POSITIVE}, none, PAD_AXIS_RIGHT_X_POS},
        {{SDL_GAMEPAD_AXIS_RIGHTX, AXIS_SIGN_NEGATIVE}, none, PAD_AXIS_RIGHT_X_NEG},
        {{SDL_GAMEPAD_AXIS_RIGHTY, AXIS_SIGN_NEGATIVE}, none, PAD_AXIS_RIGHT_Y_POS},
        {{SDL_GAMEPAD_AXIS_RIGHTY, AXIS_SIGN_POSITIVE}, none, PAD_AXIS_RIGHT_Y_NEG},
        {{SDL_GAMEPAD_AXIS_LEFT_TRIGGER, AXIS_SIGN_POSITIVE}, none, PAD_AXIS_TRIGGER_L},
        {{SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, AXIS_SIGN_POSITIVE}, none, PAD_AXIS_TRIGGER_R},
    }};
}

PadLayout default_layout(PADControllerType type) {
    PadLayout layout;
    layout.axes = default_axes();
    for (size_t i = 0; i < PAD_BUTTON_COUNT; ++i) {
        layout.buttons[i] = {PAD_NATIVE_BUTTON_INVALID, kButtonOrder[i]};
    }
    set_native(layout, PAD_BUTTON_START, SDL_GAMEPAD_BUTTON_START);
    set_native(layout, PAD_BUTTON_UP, SDL_GAMEPAD_BUTTON_DPAD_UP);
    set_native(layout, PAD_BUTTON_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    set_native(layout, PAD_BUTTON_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    set_native(layout, PAD_BUTTON_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    if (type == PAD_TYPE_GAMECUBE) {
        // Aurora's own table for the adapter: L and R are the triggers' physical clicks.
        apply_face_preset(layout, FacePreset::GameCube);
        set_native(layout, PAD_TRIGGER_Z, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        set_native(layout, PAD_TRIGGER_L, SDL_GAMEPAD_BUTTON_MISC3);
        set_native(layout, PAD_TRIGGER_R, SDL_GAMEPAD_BUTTON_MISC4);
        layout.emulateTriggers = false;
        return layout;
    }
    if (type == PAD_TYPE_NSO_GAMECUBE) {
        apply_face_preset(layout, FacePreset::GameCube);
        set_native(layout, PAD_TRIGGER_Z, SDL_GAMEPAD_BUTTON_BACK);
        set_native(layout, PAD_TRIGGER_L, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        set_native(layout, PAD_TRIGGER_R, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        layout.emulateTriggers = false;
        return layout;
    }
    apply_face_preset(layout, FacePreset::Nintendo);
    apply_shoulder_preset(layout, ShoulderPreset::Triggers);
    return layout;
}

PADDefaultMapping default_mapping(PADControllerType type) {
    const PadLayout layout = default_layout(type);
    PADDefaultMapping mapping{};
    std::copy(layout.buttons.begin(), layout.buttons.end(), mapping.buttons);
    std::copy(layout.axes.begin(), layout.axes.end(), mapping.axes);
    return mapping;
}

FacePreset default_face_preset(PADControllerType type) {
    return is_gamecube_type(type) ? FacePreset::GameCube : FacePreset::Nintendo;
}

void apply_face_preset(PadLayout& layout, FacePreset preset) {
    const FaceTable* table = face_table(preset);
    if (table == nullptr) {
        return;
    }
    // A face button another row had (a custom layout put Start on a face button) leaves that row.
    for (auto& m : layout.buttons) {
        const bool face = (m.padButton & kFaceBits) == m.padButton;
        if (!face && (m.nativeButton == table->a || m.nativeButton == table->b || m.nativeButton == table->x ||
                         m.nativeButton == table->y)) {
            m.nativeButton = PAD_NATIVE_BUTTON_INVALID;
        }
    }
    set_native(layout, PAD_BUTTON_A, table->a);
    set_native(layout, PAD_BUTTON_B, table->b);
    set_native(layout, PAD_BUTTON_X, table->x);
    set_native(layout, PAD_BUTTON_Y, table->y);
}

void apply_shoulder_preset(PadLayout& layout, ShoulderPreset preset) {
    const auto clear_native = [&layout](uint32_t native) {
        for (auto& m : layout.buttons) {
            if (m.nativeButton == native && m.padButton != PAD_TRIGGER_L && m.padButton != PAD_TRIGGER_R &&
                m.padButton != PAD_TRIGGER_Z) {
                m.nativeButton = PAD_NATIVE_BUTTON_INVALID;
            }
        }
    };
    PADAxisMapping* tl = axis_slot(layout, PAD_AXIS_TRIGGER_L);
    PADAxisMapping* tr = axis_slot(layout, PAD_AXIS_TRIGGER_R);
    switch (preset) {
    case ShoulderPreset::Triggers:
        clear_native(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        set_native(layout, PAD_TRIGGER_L, PAD_NATIVE_BUTTON_INVALID);
        set_native(layout, PAD_TRIGGER_R, PAD_NATIVE_BUTTON_INVALID);
        set_native(layout, PAD_TRIGGER_Z, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        if (tl != nullptr) {
            *tl = {{SDL_GAMEPAD_AXIS_LEFT_TRIGGER, AXIS_SIGN_POSITIVE}, -1, PAD_AXIS_TRIGGER_L};
        }
        if (tr != nullptr) {
            *tr = {{SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, AXIS_SIGN_POSITIVE}, -1, PAD_AXIS_TRIGGER_R};
        }
        layout.emulateTriggers = true;
        break;
    case ShoulderPreset::Bumpers:
        clear_native(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        clear_native(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        clear_native(PAD_NATIVE_BUTTON_RIGHT_TRIGGER);
        set_native(layout, PAD_TRIGGER_L, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        set_native(layout, PAD_TRIGGER_R, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        set_native(layout, PAD_TRIGGER_Z, PAD_NATIVE_BUTTON_RIGHT_TRIGGER);
        // RT is Z now; neither trigger feeds the analog L/R (a digital press reads as full anyway).
        if (tl != nullptr) {
            *tl = {{-1, AXIS_SIGN_POSITIVE}, -1, PAD_AXIS_TRIGGER_L};
        }
        if (tr != nullptr) {
            *tr = {{-1, AXIS_SIGN_POSITIVE}, -1, PAD_AXIS_TRIGGER_R};
        }
        layout.emulateTriggers = false;
        break;
    default:
        break;
    }
}

FacePreset detect_face_preset(const PadLayout& layout) {
    const uint32_t a = native_for(layout, PAD_BUTTON_A);
    const uint32_t b = native_for(layout, PAD_BUTTON_B);
    const uint32_t x = native_for(layout, PAD_BUTTON_X);
    const uint32_t y = native_for(layout, PAD_BUTTON_Y);
    for (const FacePreset preset : {FacePreset::Nintendo, FacePreset::XboxPlayStation, FacePreset::GameCube}) {
        const FaceTable* t = face_table(preset);
        if (a == t->a && b == t->b && x == t->x && y == t->y) {
            return preset;
        }
    }
    return FacePreset::Custom;
}

ShoulderPreset detect_shoulder_preset(const PadLayout& layout) {
    const uint32_t l = native_for(layout, PAD_TRIGGER_L);
    const uint32_t r = native_for(layout, PAD_TRIGGER_R);
    const uint32_t z = native_for(layout, PAD_TRIGGER_Z);
    const PADAxisMapping* tl = axis_slot(layout, PAD_AXIS_TRIGGER_L);
    const PADAxisMapping* tr = axis_slot(layout, PAD_AXIS_TRIGGER_R);
    if (l == PAD_NATIVE_BUTTON_INVALID && r == PAD_NATIVE_BUTTON_INVALID && z == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER &&
        layout.emulateTriggers && axis_is(tl, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, AXIS_SIGN_POSITIVE) &&
        axis_is(tr, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, AXIS_SIGN_POSITIVE))
    {
        return ShoulderPreset::Triggers;
    }
    if (l == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER && r == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER &&
        z == PAD_NATIVE_BUTTON_RIGHT_TRIGGER && axis_unbound(tl) && axis_unbound(tr))
    {
        return ShoulderPreset::Bumpers;
    }
    return ShoulderPreset::Custom;
}

uint32_t native_for(const PadLayout& layout, uint16_t padButton) {
    for (const auto& m : layout.buttons) {
        if (m.padButton == padButton) {
            return m.nativeButton;
        }
    }
    return PAD_NATIVE_BUTTON_INVALID;
}

uint16_t pad_button_for(const PadLayout& layout, uint32_t native) {
    if (native == PAD_NATIVE_BUTTON_INVALID) {
        return 0;
    }
    for (const auto& m : layout.buttons) {
        if (m.nativeButton == native) {
            return m.padButton;
        }
    }
    return 0;
}

bool sticks_swapped(const PadLayout& layout) {
    const PADAxisMapping* lx = axis_slot(layout, PAD_AXIS_LEFT_X_POS);
    const PADAxisMapping* rx = axis_slot(layout, PAD_AXIS_RIGHT_X_POS);
    return lx != nullptr && rx != nullptr && lx->nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_RIGHTX &&
           rx->nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_LEFTX;
}

void swap_sticks(PadLayout& layout) {
    constexpr std::pair<uint16_t, uint16_t> kPairs[] = {{PAD_AXIS_LEFT_X_POS, PAD_AXIS_RIGHT_X_POS},
        {PAD_AXIS_LEFT_X_NEG, PAD_AXIS_RIGHT_X_NEG}, {PAD_AXIS_LEFT_Y_POS, PAD_AXIS_RIGHT_Y_POS},
        {PAD_AXIS_LEFT_Y_NEG, PAD_AXIS_RIGHT_Y_NEG}};
    for (const auto& [a, b] : kPairs) {
        PADAxisMapping* ma = axis_slot(layout, a);
        PADAxisMapping* mb = axis_slot(layout, b);
        if (ma != nullptr && mb != nullptr) {
            std::swap(ma->nativeAxis, mb->nativeAxis);
            std::swap(ma->nativeButton, mb->nativeButton);
        }
    }
}

ShoulderBindResult bind_shoulder(PadLayout& layout, bool left, const ShoulderSource& source) {
    ShoulderBindResult result;
    const uint16_t padButton = left ? PAD_TRIGGER_L : PAD_TRIGGER_R;
    const uint16_t padAxis = left ? PAD_AXIS_TRIGGER_L : PAD_AXIS_TRIGGER_R;
    const uint16_t otherAxis = left ? PAD_AXIS_TRIGGER_R : PAD_AXIS_TRIGGER_L;
    PADButtonMapping* digital = slot(layout, padButton);
    PADAxisMapping* analog = axis_slot(layout, padAxis);
    if (digital == nullptr || analog == nullptr) {
        return result;
    }
    const uint32_t oldNative = digital->nativeButton;

    if (source.kind == ShoulderSource::Kind::Trigger) {
        if (source.axis != SDL_GAMEPAD_AXIS_LEFT_TRIGGER && source.axis != SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) {
            return result;
        }
        const PADAxisMapping wanted{{source.axis, AXIS_SIGN_POSITIVE}, -1, padAxis};
        if (oldNative == PAD_NATIVE_BUTTON_INVALID && axis_is(analog, source.axis, AXIS_SIGN_POSITIVE) &&
            layout.emulateTriggers)
        {
            return result; // already exactly this
        }
        const PADSignedNativeAxis oldAxis = analog->nativeAxis;
        // The other analog trigger on the same axis takes this side's old axis.
        if (PADAxisMapping* other = axis_slot(layout, otherAxis); axis_is(other, source.axis, AXIS_SIGN_POSITIVE)) {
            other->nativeAxis = oldAxis.nativeAxis == source.axis ? PADSignedNativeAxis{-1, AXIS_SIGN_POSITIVE} : oldAxis;
            other->nativeButton = -1;
            result.displacedAxis = otherAxis;
            result.displacedUnbound = other->nativeAxis.nativeAxis < 0;
        }
        // A button row reading this trigger as a button (Z on RT) takes L/R's old digital button.
        const uint32_t pseudo =
            source.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? PAD_NATIVE_BUTTON_LEFT_TRIGGER : PAD_NATIVE_BUTTON_RIGHT_TRIGGER;
        for (auto& m : layout.buttons) {
            if (m.padButton != padButton && m.nativeButton == pseudo) {
                m.nativeButton = oldNative;
                result.displacedButton = m.padButton;
                result.displacedUnbound = oldNative == PAD_NATIVE_BUTTON_INVALID;
            }
        }
        *analog = wanted;
        digital->nativeButton = PAD_NATIVE_BUTTON_INVALID; // Aurora presses L/R from the trigger
        layout.emulateTriggers = true;
        result.changed = true;
        return result;
    }

    if (source.button == PAD_NATIVE_BUTTON_INVALID || source.button == oldNative) {
        return result;
    }
    for (auto& m : layout.buttons) {
        if (m.padButton != padButton && m.nativeButton == source.button) {
            m.nativeButton = oldNative;
            result.displacedButton = m.padButton;
            result.displacedUnbound = oldNative == PAD_NATIVE_BUTTON_INVALID;
        }
    }
    digital->nativeButton = source.button;
    result.changed = true;
    return result;
}

uint16_t remap_menu_buttons(uint16_t buttons, MenuButtons mode, const PadLayout* layout) {
    if (mode == MenuButtons::Match || layout == nullptr) {
        return buttons;
    }
    const bool bottom = mode == MenuButtons::BottomConfirm;
    const uint16_t confirm = face_bit(*layout, bottom ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST);
    uint16_t back = face_bit(*layout, bottom ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH);
    if (confirm == 0 || back == 0 || confirm == back) {
        return buttons; // a custom layout without both buttons on face bits: nothing sensible to do
    }
    // Confirm's bit to A, then Back's bit (where the first swap left it) to B.
    buttons = swap_bits(buttons, confirm, PAD_BUTTON_A);
    if (back == PAD_BUTTON_A) {
        back = confirm;
    }
    return swap_bits(buttons, back, PAD_BUTTON_B);
}

uint16_t menu_bit_for_native(const PadLayout& layout, MenuButtons mode, uint32_t native) {
    return remap_menu_buttons(pad_button_for(layout, native), mode, &layout);
}

uint16_t menu_edge_step(MenuEdgeState& state, uint16_t raw, uint16_t mapped, bool menu) {
    const uint16_t now = menu ? mapped : raw;
    if (menu != state.menu) {
        const uint16_t before = state.menu ? mapped : raw; // what the same held buttons gave a frame ago
        state.menu = menu;
        state.heldBack = static_cast<uint16_t>(now & ~before);
    }
    state.heldBack &= now; // released buttons count again
    return static_cast<uint16_t>(now & ~state.heldBack);
}

void menu_edge_reset(MenuEdgeState& state, bool menu) {
    state.menu = menu;
    state.heldBack = 0;
}

} // namespace mppm::controls
