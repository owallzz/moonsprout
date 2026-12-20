// Self-test of the pure half of port/launcher/controller_layout (mppm/controller_layout.hpp):
// `ninja -C build-pc controller_layout_test`, then run it (CTest label unit). No controller, disc or
// Aurora state: default tables for every controller type, preset apply/detect round trips, the
// per-player Menu Buttons remap (a bijection that keeps every other bit) and its edge-suppression
// state machine, L/R button-vs-trigger binding, and the stick swap. Exit code 0 = all passed.
#include "mppm/controller_layout.hpp"

#include <SDL3/SDL_gamepad.h>

#include <bit>
#include <cstdio>
#include <vector>

using namespace mppm;
using namespace mppm::controls;

namespace {

int sFailures = 0;
int sChecks = 0;
#define CHECK(cond)                                                                                     \
    do {                                                                                                \
        ++sChecks;                                                                                      \
        if (!(cond)) {                                                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            ++sFailures;                                                                                \
        }                                                                                               \
    } while (0)

constexpr PADControllerType kStandardTypes[] = {
    PAD_TYPE_STANDARD, PAD_TYPE_XBOX360, PAD_TYPE_XBOXONE, PAD_TYPE_PS3, PAD_TYPE_PS4, PAD_TYPE_PS5,
    PAD_TYPE_SWITCH_PROCON, PAD_TYPE_JOYCON_LEFT, PAD_TYPE_JOYCON_RIGHT, PAD_TYPE_JOYCON_PAIR,
};
constexpr FacePreset kFacePresets[] = {FacePreset::Nintendo, FacePreset::XboxPlayStation, FacePreset::GameCube};
constexpr ShoulderPreset kShoulderPresets[] = {ShoulderPreset::Triggers, ShoulderPreset::Bumpers};
constexpr MenuButtons kModes[] = {MenuButtons::Match, MenuButtons::BottomConfirm, MenuButtons::RightConfirm};

const PADAxisMapping& axis(const PadLayout& layout, uint16_t padAxis) {
    for (const auto& m : layout.axes) {
        if (m.padAxis == padAxis) {
            return m;
        }
    }
    static const PADAxisMapping kNone{{-1, AXIS_SIGN_POSITIVE}, -1, 0xffff};
    return kNone;
}

bool same_buttons(const PadLayout& a, const PadLayout& b) {
    for (size_t i = 0; i < a.buttons.size(); ++i) {
        if (a.buttons[i].padButton != b.buttons[i].padButton || a.buttons[i].nativeButton != b.buttons[i].nativeButton) {
            return false;
        }
    }
    return true;
}

bool same_axes(const PadLayout& a, const PadLayout& b) {
    for (size_t i = 0; i < a.axes.size(); ++i) {
        const auto& x = a.axes[i];
        const auto& y = b.axes[i];
        if (x.padAxis != y.padAxis || x.nativeAxis.nativeAxis != y.nativeAxis.nativeAxis ||
            x.nativeAxis.sign != y.nativeAxis.sign || x.nativeButton != y.nativeButton) {
            return false;
        }
    }
    return true;
}

// No native button drives two GameCube buttons.
bool no_duplicates(const PadLayout& layout) {
    for (size_t i = 0; i < layout.buttons.size(); ++i) {
        for (size_t j = i + 1; j < layout.buttons.size(); ++j) {
            if (layout.buttons[i].nativeButton != PAD_NATIVE_BUTTON_INVALID &&
                layout.buttons[i].nativeButton == layout.buttons[j].nativeButton) {
                return false;
            }
        }
    }
    return true;
}

void test_defaults() {
    for (const PADControllerType type : kStandardTypes) {
        const PadLayout layout = default_layout(type);
        CHECK(!is_gamecube_type(type));
        CHECK(default_face_preset(type) == FacePreset::Nintendo);
        // Nintendo positional: East=A, South=B, North=X, West=Y.
        CHECK(native_for(layout, PAD_BUTTON_A) == SDL_GAMEPAD_BUTTON_EAST);
        CHECK(native_for(layout, PAD_BUTTON_B) == SDL_GAMEPAD_BUTTON_SOUTH);
        CHECK(native_for(layout, PAD_BUTTON_X) == SDL_GAMEPAD_BUTTON_NORTH);
        CHECK(native_for(layout, PAD_BUTTON_Y) == SDL_GAMEPAD_BUTTON_WEST);
        CHECK(native_for(layout, PAD_TRIGGER_Z) == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        CHECK(native_for(layout, PAD_BUTTON_START) == SDL_GAMEPAD_BUTTON_START);
        CHECK(native_for(layout, PAD_BUTTON_UP) == SDL_GAMEPAD_BUTTON_DPAD_UP);
        CHECK(native_for(layout, PAD_BUTTON_DOWN) == SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        CHECK(native_for(layout, PAD_BUTTON_LEFT) == SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        CHECK(native_for(layout, PAD_BUTTON_RIGHT) == SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        // L and R come from the analog triggers.
        CHECK(native_for(layout, PAD_TRIGGER_L) == PAD_NATIVE_BUTTON_INVALID);
        CHECK(native_for(layout, PAD_TRIGGER_R) == PAD_NATIVE_BUTTON_INVALID);
        CHECK(layout.emulateTriggers);
        CHECK(axis(layout, PAD_AXIS_TRIGGER_L).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
        CHECK(axis(layout, PAD_AXIS_TRIGGER_L).nativeAxis.sign == AXIS_SIGN_POSITIVE);
        CHECK(axis(layout, PAD_AXIS_TRIGGER_R).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
        // Sticks: SDL's y axis points down, so GameCube up is SDL negative.
        CHECK(axis(layout, PAD_AXIS_LEFT_X_POS).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_LEFTX);
        CHECK(axis(layout, PAD_AXIS_LEFT_X_POS).nativeAxis.sign == AXIS_SIGN_POSITIVE);
        CHECK(axis(layout, PAD_AXIS_LEFT_X_NEG).nativeAxis.sign == AXIS_SIGN_NEGATIVE);
        CHECK(axis(layout, PAD_AXIS_LEFT_Y_POS).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_LEFTY);
        CHECK(axis(layout, PAD_AXIS_LEFT_Y_POS).nativeAxis.sign == AXIS_SIGN_NEGATIVE);
        CHECK(axis(layout, PAD_AXIS_LEFT_Y_NEG).nativeAxis.sign == AXIS_SIGN_POSITIVE);
        CHECK(axis(layout, PAD_AXIS_RIGHT_X_POS).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_RIGHTX);
        CHECK(axis(layout, PAD_AXIS_RIGHT_Y_POS).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_RIGHTY);
        CHECK(axis(layout, PAD_AXIS_RIGHT_Y_POS).nativeAxis.sign == AXIS_SIGN_NEGATIVE);
        CHECK(detect_face_preset(layout) == FacePreset::Nintendo);
        CHECK(detect_shoulder_preset(layout) == ShoulderPreset::Triggers);
        CHECK(no_duplicates(layout));
        CHECK(!sticks_swapped(layout));

        // What PADSetDefaultMapping receives is the same table.
        const PADDefaultMapping mapping = default_mapping(type);
        bool same = true;
        for (size_t i = 0; i < PAD_BUTTON_COUNT; ++i) {
            same = same && mapping.buttons[i].padButton == layout.buttons[i].padButton &&
                   mapping.buttons[i].nativeButton == layout.buttons[i].nativeButton;
        }
        for (size_t i = 0; i < PAD_AXIS_COUNT; ++i) {
            same = same && mapping.axes[i].padAxis == layout.axes[i].padAxis &&
                   mapping.axes[i].nativeAxis.nativeAxis == layout.axes[i].nativeAxis.nativeAxis;
        }
        CHECK(same);
    }

    // GameCube adapters: Aurora's own 1:1 table, physical trigger clicks, no emulation.
    const PadLayout gc = default_layout(PAD_TYPE_GAMECUBE);
    CHECK(is_gamecube_type(PAD_TYPE_GAMECUBE));
    CHECK(default_face_preset(PAD_TYPE_GAMECUBE) == FacePreset::GameCube);
    CHECK(detect_face_preset(gc) == FacePreset::GameCube);
    CHECK(native_for(gc, PAD_BUTTON_A) == SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(native_for(gc, PAD_BUTTON_B) == SDL_GAMEPAD_BUTTON_WEST);
    CHECK(native_for(gc, PAD_BUTTON_X) == SDL_GAMEPAD_BUTTON_EAST);
    CHECK(native_for(gc, PAD_BUTTON_Y) == SDL_GAMEPAD_BUTTON_NORTH);
    CHECK(native_for(gc, PAD_TRIGGER_Z) == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(native_for(gc, PAD_TRIGGER_L) == SDL_GAMEPAD_BUTTON_MISC3);
    CHECK(native_for(gc, PAD_TRIGGER_R) == SDL_GAMEPAD_BUTTON_MISC4);
    CHECK(!gc.emulateTriggers);
    CHECK(no_duplicates(gc));

    const PadLayout nso = default_layout(PAD_TYPE_NSO_GAMECUBE);
    CHECK(is_gamecube_type(PAD_TYPE_NSO_GAMECUBE));
    CHECK(detect_face_preset(nso) == FacePreset::GameCube);
    CHECK(native_for(nso, PAD_TRIGGER_Z) == SDL_GAMEPAD_BUTTON_BACK);
    CHECK(native_for(nso, PAD_TRIGGER_L) == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    CHECK(native_for(nso, PAD_TRIGGER_R) == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(!nso.emulateTriggers);
    CHECK(no_duplicates(nso));
}

void test_presets() {
    for (const FacePreset face : kFacePresets) {
        for (const ShoulderPreset shoulder : kShoulderPresets) {
            PadLayout layout = default_layout(PAD_TYPE_XBOXONE);
            apply_face_preset(layout, face);
            apply_shoulder_preset(layout, shoulder);
            CHECK(detect_face_preset(layout) == face);
            CHECK(detect_shoulder_preset(layout) == shoulder);
            CHECK(no_duplicates(layout));
            // Applying the other half again does not disturb this one.
            apply_face_preset(layout, face);
            CHECK(detect_shoulder_preset(layout) == shoulder);
            apply_shoulder_preset(layout, shoulder);
            CHECK(detect_face_preset(layout) == face);
        }
    }

    // Xbox / PlayStation: positional South=A, East=B, West=X, North=Y.
    PadLayout xbox = default_layout(PAD_TYPE_PS5);
    apply_face_preset(xbox, FacePreset::XboxPlayStation);
    CHECK(native_for(xbox, PAD_BUTTON_A) == SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(native_for(xbox, PAD_BUTTON_B) == SDL_GAMEPAD_BUTTON_EAST);
    CHECK(native_for(xbox, PAD_BUTTON_X) == SDL_GAMEPAD_BUTTON_WEST);
    CHECK(native_for(xbox, PAD_BUTTON_Y) == SDL_GAMEPAD_BUTTON_NORTH);

    // Bumpers: LB/RB digital L/R, RT read as a button for Z, analog triggers unbound.
    PadLayout bumpers = default_layout(PAD_TYPE_SWITCH_PROCON);
    apply_shoulder_preset(bumpers, ShoulderPreset::Bumpers);
    CHECK(native_for(bumpers, PAD_TRIGGER_L) == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    CHECK(native_for(bumpers, PAD_TRIGGER_R) == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(native_for(bumpers, PAD_TRIGGER_Z) == PAD_NATIVE_BUTTON_RIGHT_TRIGGER);
    CHECK(axis(bumpers, PAD_AXIS_TRIGGER_L).nativeAxis.nativeAxis < 0);
    CHECK(axis(bumpers, PAD_AXIS_TRIGGER_R).nativeAxis.nativeAxis < 0);
    CHECK(!bumpers.emulateTriggers);

    // Round trip back to the defaults restores the default table exactly.
    PadLayout round = default_layout(PAD_TYPE_XBOX360);
    apply_face_preset(round, FacePreset::GameCube);
    apply_shoulder_preset(round, ShoulderPreset::Bumpers);
    apply_face_preset(round, FacePreset::Nintendo);
    apply_shoulder_preset(round, ShoulderPreset::Triggers);
    const PadLayout def = default_layout(PAD_TYPE_XBOX360);
    CHECK(same_buttons(round, def));
    CHECK(same_axes(round, def));
    CHECK(round.emulateTriggers == def.emulateTriggers);

    // Custom: anything that matches no preset.
    PadLayout custom = default_layout(PAD_TYPE_STANDARD);
    for (auto& m : custom.buttons) {
        if (m.padButton == PAD_BUTTON_X) {
            m.nativeButton = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
        }
    }
    CHECK(detect_face_preset(custom) == FacePreset::Custom);
    CHECK(detect_shoulder_preset(custom) == ShoulderPreset::Triggers);
    for (auto& m : custom.buttons) {
        if (m.padButton == PAD_TRIGGER_Z) {
            m.nativeButton = SDL_GAMEPAD_BUTTON_BACK;
        }
    }
    CHECK(detect_shoulder_preset(custom) == ShoulderPreset::Custom);
    custom = default_layout(PAD_TYPE_STANDARD);
    custom.emulateTriggers = false; // the analog triggers no longer press L/R
    CHECK(detect_shoulder_preset(custom) == ShoulderPreset::Custom);

    // A face preset takes its buttons back from a row that borrowed one.
    PadLayout borrowed = default_layout(PAD_TYPE_STANDARD);
    for (auto& m : borrowed.buttons) {
        if (m.padButton == PAD_BUTTON_START) {
            m.nativeButton = SDL_GAMEPAD_BUTTON_SOUTH;
        }
    }
    apply_face_preset(borrowed, FacePreset::XboxPlayStation);
    CHECK(no_duplicates(borrowed));
    CHECK(native_for(borrowed, PAD_BUTTON_A) == SDL_GAMEPAD_BUTTON_SOUTH);
    CHECK(native_for(borrowed, PAD_BUTTON_START) == PAD_NATIVE_BUTTON_INVALID);
}

void test_menu_remap() {
    constexpr uint16_t kFace = PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X | PAD_BUTTON_Y;
    for (const FacePreset face : kFacePresets) {
        PadLayout layout = default_layout(PAD_TYPE_STANDARD);
        apply_face_preset(layout, face);
        for (const MenuButtons mode : kModes) {
            // A bijection on all button states that never adds, drops or moves a non-face bit.
            std::vector<bool> seen(0x10000, false);
            bool injective = true;
            bool bitsKept = true;
            for (uint32_t v = 0; v < 0x10000; ++v) {
                const uint16_t out = remap_menu_buttons(static_cast<uint16_t>(v), mode, &layout);
                injective = injective && !seen[out];
                seen[out] = true;
                bitsKept = bitsKept && std::popcount(out) == std::popcount(v) && (out & ~kFace) == (v & ~kFace);
            }
            CHECK(injective);
            CHECK(bitsKept);

            // The chosen physical button confirms and the other backs out.
            const uint16_t south = pad_button_for(layout, SDL_GAMEPAD_BUTTON_SOUTH);
            const uint16_t east = pad_button_for(layout, SDL_GAMEPAD_BUTTON_EAST);
            if (mode == MenuButtons::Match) {
                for (uint32_t v = 0; v < 0x10000; v += 37) {
                    CHECK(remap_menu_buttons(static_cast<uint16_t>(v), mode, &layout) == v);
                }
            } else {
                const bool bottom = mode == MenuButtons::BottomConfirm;
                CHECK(remap_menu_buttons(bottom ? south : east, mode, &layout) == PAD_BUTTON_A);
                CHECK(remap_menu_buttons(bottom ? east : south, mode, &layout) == PAD_BUTTON_B);
                CHECK(menu_bit_for_native(layout, mode, bottom ? SDL_GAMEPAD_BUTTON_SOUTH : SDL_GAMEPAD_BUTTON_EAST) ==
                      PAD_BUTTON_A);
                CHECK(menu_bit_for_native(layout, mode, bottom ? SDL_GAMEPAD_BUTTON_EAST : SDL_GAMEPAD_BUTTON_SOUTH) ==
                      PAD_BUTTON_B);
            }
        }
    }

    // Already matching layouts are untouched: Nintendo + Right, Xbox + Bottom.
    const PadLayout nintendo = default_layout(PAD_TYPE_SWITCH_PROCON);
    CHECK(remap_menu_buttons(PAD_BUTTON_A, MenuButtons::RightConfirm, &nintendo) == PAD_BUTTON_A);
    CHECK(remap_menu_buttons(PAD_BUTTON_B, MenuButtons::RightConfirm, &nintendo) == PAD_BUTTON_B);
    // Nintendo + Bottom swaps A and B (South gives B in play, A in menus).
    CHECK(remap_menu_buttons(PAD_BUTTON_B, MenuButtons::BottomConfirm, &nintendo) == PAD_BUTTON_A);
    CHECK(remap_menu_buttons(PAD_BUTTON_A, MenuButtons::BottomConfirm, &nintendo) == PAD_BUTTON_B);
    CHECK(remap_menu_buttons(PAD_BUTTON_X | PAD_BUTTON_START, MenuButtons::BottomConfirm, &nintendo) ==
          (PAD_BUTTON_X | PAD_BUTTON_START));
    // GameCube layout + Right: East is X in play, so X and B... East confirms (A), South (A in play) backs (B).
    PadLayout gcLayout = default_layout(PAD_TYPE_STANDARD);
    apply_face_preset(gcLayout, FacePreset::GameCube);
    CHECK(remap_menu_buttons(PAD_BUTTON_X, MenuButtons::RightConfirm, &gcLayout) == PAD_BUTTON_A);
    CHECK(remap_menu_buttons(PAD_BUTTON_A, MenuButtons::RightConfirm, &gcLayout) == PAD_BUTTON_B);
    CHECK(remap_menu_buttons(PAD_BUTTON_B, MenuButtons::RightConfirm, &gcLayout) == PAD_BUTTON_X);

    // No layout (keyboard only), or a custom layout without both buttons on face bits: no remap.
    CHECK(remap_menu_buttons(PAD_BUTTON_B, MenuButtons::BottomConfirm, nullptr) == PAD_BUTTON_B);
    PadLayout odd = default_layout(PAD_TYPE_STANDARD);
    for (auto& m : odd.buttons) {
        if (m.padButton == PAD_BUTTON_B) {
            m.nativeButton = PAD_NATIVE_BUTTON_INVALID; // South does nothing
        }
    }
    CHECK(remap_menu_buttons(PAD_BUTTON_A, MenuButtons::BottomConfirm, &odd) == PAD_BUTTON_A);
}

void test_menu_edges() {
    const PadLayout layout = default_layout(PAD_TYPE_SWITCH_PROCON); // South = B in play
    const auto step = [&layout](MenuEdgeState& state, uint16_t raw, bool menu) {
        return menu_edge_step(state, raw, remap_menu_buttons(raw, MenuButtons::BottomConfirm, &layout), menu);
    };

    // Whistling (South held) when a menu opens: the held button must not confirm in the menu.
    MenuEdgeState state;
    menu_edge_reset(state, false);
    CHECK(step(state, PAD_BUTTON_B, false) == PAD_BUTTON_B);
    CHECK(step(state, PAD_BUTTON_B, true) == 0); // still held: neither B nor the remapped A
    CHECK(step(state, PAD_BUTTON_B, true) == 0);
    CHECK(step(state, 0, true) == 0);            // released
    CHECK(step(state, PAD_BUTTON_B, true) == PAD_BUTTON_A); // pressed again: confirms

    // Confirming out of a menu with South held: it must not whistle in play until released.
    CHECK(step(state, PAD_BUTTON_B, false) == 0);
    CHECK(step(state, PAD_BUTTON_B | PAD_BUTTON_X, false) == PAD_BUTTON_X); // other buttons pass
    CHECK(step(state, 0, false) == 0);
    CHECK(step(state, PAD_BUTTON_B, false) == PAD_BUTTON_B);

    // A button that means the same in both (X) carries over a switch without a gap.
    menu_edge_reset(state, false);
    CHECK(step(state, PAD_BUTTON_X, false) == PAD_BUTTON_X);
    CHECK(step(state, PAD_BUTTON_X, true) == PAD_BUTTON_X);

    // Holding nothing across a switch: nothing to suppress.
    menu_edge_reset(state, true);
    CHECK(step(state, 0, false) == 0);
    CHECK(step(state, PAD_BUTTON_A, false) == PAD_BUTTON_A);

    // Match mode never suppresses anything.
    MenuEdgeState match;
    menu_edge_reset(match, false);
    CHECK(menu_edge_step(match, PAD_BUTTON_A, PAD_BUTTON_A, false) == PAD_BUTTON_A);
    CHECK(menu_edge_step(match, PAD_BUTTON_A, PAD_BUTTON_A, true) == PAD_BUTTON_A);
}

void test_bind_shoulder() {
    // Default (Triggers): R to RB, which Z holds. Z takes R's old digital input (none): unbound.
    PadLayout layout = default_layout(PAD_TYPE_XBOXONE);
    ShoulderSource rb;
    rb.button = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    ShoulderBindResult result = bind_shoulder(layout, false, rb);
    CHECK(result.changed);
    CHECK(result.displacedButton == PAD_TRIGGER_Z);
    CHECK(result.displacedUnbound);
    CHECK(native_for(layout, PAD_TRIGGER_R) == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(native_for(layout, PAD_TRIGGER_Z) == PAD_NATIVE_BUTTON_INVALID);
    CHECK(no_duplicates(layout));
    CHECK(!bind_shoulder(layout, false, rb).changed); // the same again changes nothing

    // L to LB: nothing else used it.
    ShoulderSource lb;
    lb.button = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    result = bind_shoulder(layout, true, lb);
    CHECK(result.changed);
    CHECK(result.displacedButton == 0);
    CHECK(native_for(layout, PAD_TRIGGER_L) == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);

    // From Bumpers, R back to the RT trigger: Z (RT read as a button) takes RB, R reads RT.
    layout = default_layout(PAD_TYPE_XBOXONE);
    apply_shoulder_preset(layout, ShoulderPreset::Bumpers);
    ShoulderSource rt;
    rt.kind = ShoulderSource::Kind::Trigger;
    rt.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    result = bind_shoulder(layout, false, rt);
    CHECK(result.changed);
    CHECK(result.displacedButton == PAD_TRIGGER_Z);
    CHECK(!result.displacedUnbound);
    CHECK(native_for(layout, PAD_TRIGGER_Z) == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(native_for(layout, PAD_TRIGGER_R) == PAD_NATIVE_BUTTON_INVALID); // the digital slot is cleared
    CHECK(axis(layout, PAD_AXIS_TRIGGER_R).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    CHECK(layout.emulateTriggers);
    CHECK(detect_shoulder_preset(layout) == ShoulderPreset::Custom); // L is still LB
    ShoulderSource lt;
    lt.kind = ShoulderSource::Kind::Trigger;
    lt.axis = SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
    CHECK(bind_shoulder(layout, true, lt).changed);
    CHECK(detect_shoulder_preset(layout) == ShoulderPreset::Triggers); // back to the default
    CHECK(!bind_shoulder(layout, true, lt).changed);

    // L to the right trigger: R takes L's old trigger (they swap).
    result = bind_shoulder(layout, true, rt);
    CHECK(result.changed);
    CHECK(result.displacedAxis == PAD_AXIS_TRIGGER_R);
    CHECK(!result.displacedUnbound);
    CHECK(axis(layout, PAD_AXIS_TRIGGER_L).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    CHECK(axis(layout, PAD_AXIS_TRIGGER_R).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER);

    // A button to L that a face button uses: the face button takes L's old (none) and says so.
    layout = default_layout(PAD_TYPE_PS4);
    ShoulderSource south;
    south.button = SDL_GAMEPAD_BUTTON_SOUTH;
    result = bind_shoulder(layout, true, south);
    CHECK(result.changed);
    CHECK(result.displacedButton == PAD_BUTTON_B);
    CHECK(result.displacedUnbound);
    CHECK(no_duplicates(layout));

    // Not a trigger axis: refused.
    ShoulderSource stick;
    stick.kind = ShoulderSource::Kind::Trigger;
    stick.axis = SDL_GAMEPAD_AXIS_LEFTX;
    layout = default_layout(PAD_TYPE_PS4);
    CHECK(!bind_shoulder(layout, true, stick).changed);
}

void test_swap_sticks() {
    PadLayout layout = default_layout(PAD_TYPE_XBOX360);
    const PadLayout before = layout;
    swap_sticks(layout);
    CHECK(sticks_swapped(layout));
    CHECK(axis(layout, PAD_AXIS_LEFT_Y_POS).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_RIGHTY);
    CHECK(axis(layout, PAD_AXIS_LEFT_Y_POS).nativeAxis.sign == AXIS_SIGN_NEGATIVE);
    CHECK(axis(layout, PAD_AXIS_RIGHT_X_NEG).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_LEFTX);
    CHECK(axis(layout, PAD_AXIS_TRIGGER_L).nativeAxis.nativeAxis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER); // untouched
    swap_sticks(layout);
    CHECK(!sticks_swapped(layout));
    CHECK(same_axes(layout, before));
}

} // namespace

int main() {
    test_defaults();
    test_presets();
    test_menu_remap();
    test_menu_edges();
    test_bind_shoulder();
    test_swap_sticks();
    if (sFailures != 0) {
        std::fprintf(stderr, "controller_layout_test: %d of %d checks failed\n", sFailures, sChecks);
        return 1;
    }
    std::printf("controller_layout_test: all %d checks passed\n", sChecks);
    return 0;
}
