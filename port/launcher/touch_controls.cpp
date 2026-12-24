// Touch controls, host side (design in touch_controls.hpp).
//
// Test hook: MPPM_TOUCH_TEST plays fingers through SDL's event queue, so a run without a touchscreen
// can press the controls. A ';'-separated list of steps, each `<ms>:<action><id>[,<fx>,<fy>]`, where
// ms counts from the first frame the controls are up, action is `d` (down), `m` (move) or `u` (up)
// and fx, fy are fractions of the window. Every change of the pad is logged. Example:
// MPPM_TOUCH_TEST="500:d1,0.13,0.75;600:m1,0.2,0.75;900:d2,0.85,0.73;950:u2,0.85,0.73;1500:u1".

#include "touch_controls.hpp"
#include "touch_layout.hpp"

#include "restart.hpp"
#include "settings.hpp"
#include "ui/document.hpp"
#include "ui/input.hpp"
#include "ui/ui.hpp"

#include <mppm/launcher.hpp>

#include <p2_camera_look.h>

#include <aurora/lib/window.hpp>
#include <aurora/rmlui.hpp>
#include <dolphin/pad.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::touch {

static_assert(kPadLeft == PAD_BUTTON_LEFT && kPadRight == PAD_BUTTON_RIGHT && kPadDown == PAD_BUTTON_DOWN &&
              kPadUp == PAD_BUTTON_UP);
static_assert(kPadZ == PAD_TRIGGER_Z && kPadR == PAD_TRIGGER_R && kPadL == PAD_TRIGGER_L);
static_assert(kPadA == PAD_BUTTON_A && kPadB == PAD_BUTTON_B && kPadX == PAD_BUTTON_X && kPadY == PAD_BUTTON_Y &&
              kPadStart == PAD_BUTTON_START);

namespace {

constexpr Sint16 kAxisWake = 16384;
// The turn, in rad, of a thumb dragged as far as the picture is high, at 100% speed: a comfortable
// drag, a third of that, is a quarter turn.
constexpr float kTurnPerHeight = 4.5f;

Fingers sFingers;
Layout sLayout;
bool sTouchMode    = false; // the last input was a finger (Android: also before any input)
bool sGameMenu     = true;  // one of the game's own menus or a cutscene is up
bool sVirtual      = false; // Aurora's virtual pad is on
bool sMouseControl = false; // owns_pointer()
bool sBatchMenu    = false; // a launcher menu was up before this batch of events
bool sTest         = false;
float sTurn        = 0.0f; // camera motion the game has not read yet, in rad
Pad sLogged;

bool launcher_menu_up() {
    return !launcher::game_booted() || launcher::prelaunch_open() || ui::is_prelaunch_open() ||
           ui::any_document_visible();
}

bool shown() { return active() && !launcher_menu_up(); }

// A finger in this batch may act on the controls. A tap that just closed a launcher menu may not:
// the UI has handled the whole batch already, so that menu is gone by now.
bool takes_fingers() { return !sBatchMenu && !launcher_menu_up(); }

void refresh_layout() {
    auto* context = aurora::rmlui::get_context();
    if (context == nullptr) {
        sLayout = {};
        return;
    }
    const Rml::Vector2i size = context->GetDimensions();
    const ui::Insets safe    = ui::safe_area_insets(context);
    const Layout layout = make_layout(static_cast<float>(size.x), static_cast<float>(size.y),
                                      {safe.top, safe.right, safe.bottom, safe.left}, settings().input.touchSize.get());
    if (layout.width != sLayout.width || layout.height != sLayout.height) {
        sFingers.reset(); // where they landed means nothing on the new size
    }
    sLayout = layout;
}

// Hands the fingers to Aurora. The pad stays connected (neutral) while the controls are only hidden
// behind a menu, so the game does not see a controller come and go.
void publish() {
    if (!sTouchMode || !settings().input.touchControls.get()) {
        if (sVirtual) {
            PADClearVirtualStatus(PAD_CHAN0);
            sVirtual = false;
        }
        return;
    }
    const Pad pad = sFingers.pad();
    PADStatus status{};
    status.button       = pad.buttons;
    status.stickX       = pad.stickX;
    status.stickY       = pad.stickY;
    status.substickX    = pad.cX;
    status.substickY    = pad.cY;
    status.triggerLeft  = (pad.buttons & kPadL) != 0 ? 255 : 0;
    status.triggerRight = (pad.buttons & kPadR) != 0 ? 255 : 0;
    PADSetVirtualStatus(PAD_CHAN0, &status);
    sVirtual = true;
    if (sTest && !(pad == sLogged)) {
        sLogged = pad;
        std::fprintf(stderr, "mppm: touch: buttons %04x stick %d,%d c %d,%d menu %d\n", pad.buttons, pad.stickX,
                     pad.stickY, pad.cX, pad.cY, sGameMenu ? 1 : 0);
    }
}

void set_touch_mode(bool on) {
    if (on != sTouchMode) {
        sTouchMode    = on;
        sMouseControl = sMouseControl && on;
        sFingers.reset();
        publish();
    }
}

// Player 1's own controller. Player 2 may well play on one next to Player 1's touchscreen.
bool is_player1_gamepad(SDL_JoystickID which) {
    const s32 index      = PADGetIndexForPort(PAD_CHAN0);
    SDL_Gamepad* gamepad = index >= 0 ? PADGetSDLGamepadForIndex(static_cast<u32>(index)) : nullptr;
    return gamepad != nullptr && SDL_GetGamepadID(gamepad) == which;
}

bool is_player1_key(SDL_Scancode scancode) {
    u32 count = 0;
    const PADKeyButtonBinding* buttons = PADGetKeyButtonBindings(PAD_CHAN0, &count);
    if (buttons != nullptr && std::any_of(buttons, buttons + count, [&](const auto& b) { return b.scancode == scancode; })) {
        return true;
    }
    count = 0;
    const PADKeyAxisBinding* axes = PADGetKeyAxisBindings(PAD_CHAN0, &count);
    return axes != nullptr && std::any_of(axes, axes + count, [&](const auto& b) { return b.scancode == scancode; });
}

// A trackpad reports fingers too (every MacBook's), but only a touchscreen's are on the picture.
bool is_touchscreen(SDL_TouchID device) {
    return sTest || SDL_GetTouchDeviceType(device) == SDL_TOUCH_DEVICE_DIRECT;
}

// Player 1 took another device: the controls leave the screen.
void watch_other_devices(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_GAMEPAD_ADDED: // also sent at startup for the ones already connected
        if (is_player1_gamepad(event.gdevice.which)) {
            set_touch_mode(false);
        }
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (is_player1_gamepad(event.gbutton.which)) {
            set_touch_mode(false);
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if ((event.gaxis.value >= kAxisWake || event.gaxis.value <= -kAxisWake) &&
            is_player1_gamepad(event.gaxis.which))
        {
            set_touch_mode(false);
        }
        break;
    case SDL_EVENT_KEY_DOWN:
        if (is_player1_key(event.key.scancode)) {
            set_touch_mode(false);
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        sMouseControl = false;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (event.motion.which != SDL_TOUCH_MOUSEID) {
            sMouseControl = false;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.which != SDL_TOUCH_MOUSEID) {
            sMouseControl = false;
            set_touch_mode(false);
        }
        break;
#ifdef __ANDROID__
    case SDL_EVENT_GAMEPAD_REMOVED:
        if (PADGetIndexForPort(PAD_CHAN0) < 0) {
            set_touch_mode(true);
        }
        break;
#endif
    default:
        break;
    }
}

// ---------------------------------------------------------------------------------- the picture

const Rml::String kDocumentSource = R"RML(
<rml>
<head>
    <link type="text/rcss" href="res/rml/theme.rcss" />
    <link type="text/rcss" href="res/rml/touch.rcss" />
</head>
<body class="touch-controls">
    <touch-control id="stick" class="stick"><touch-knob id="stick-knob" /></touch-control>
    <touch-control id="c-stick" class="stick c"><touch-knob id="c-stick-knob" /></touch-control>
    <touch-control id="d-pad" class="d-pad">
        <icon class="expand-more up" /><icon class="expand-more down" />
        <icon class="chevron-left left" /><icon class="chevron-right right" />
    </touch-control>
    <touch-control id="a" class="a">A</touch-control>
    <touch-control id="b" class="b">B</touch-control>
    <touch-control id="x">X</touch-control>
    <touch-control id="y">Y</touch-control>
    <touch-control id="z" class="z">Z</touch-control>
    <touch-control id="l">L</touch-control>
    <touch-control id="r">R</touch-control>
    <touch-control id="start" class="start"><touch-bar /><touch-bar /></touch-control>
    <touch-control id="menu" class="menu"><icon class="settings" /></touch-control>
</body>
</rml>
)RML";

// In the order of Control.
constexpr std::array<const char*, kControlCount> kIds = {"stick", "c-stick", "d-pad", "a", "b", "x",
                                                         "y", "z", "l", "r", "start", "menu"};

class TouchDocument : public ui::Document {
public:
    TouchDocument() : Document(kDocumentSource, true, ui::DocumentScope::TouchControls) {
        if (mDocument == nullptr) {
            return;
        }
        for (size_t i = 0; i < kControlCount; ++i) {
            mElements[i] = mDocument->GetElementById(kIds[i]);
        }
        mKnobs = {mDocument->GetElementById("stick-knob"), mDocument->GetElementById("c-stick-knob")};
    }

    void show() override {
        if (mDocument != nullptr) {
            // Never takes focus: the game keeps the keyboard.
            mDocument->Show(Rml::ModalFlag::None, Rml::FocusFlag::None, Rml::ScrollFlag::None);
        }
    }

    void update() override {
        Document::update();
        if (mDocument == nullptr) {
            return;
        }
        const bool up = shown();
        if (up != mUp) {
            mUp = up;
            if (up) {
                show();
            } else {
                hide(false);
            }
        }
        if (!up) {
            return;
        }
        refresh_layout(); // this runs before touch::update, and the window or the size may have changed
        const int opacity = settings().input.touchOpacity.get();
        for (size_t i = 0; i < kControlCount; ++i) {
            const auto control = static_cast<Control>(i);
            Circle at = sLayout[control];
            if (i < mKnobs.size()) {
                float dx = 0.0f, dy = 0.0f;
                sFingers.stick(control, at.x, at.y, dx, dy);
                place_knob(i, at.r, dx, dy);
            }
            place(i, at);
            const bool held = sFingers.holds(control);
            if (held != mHeld[i]) {
                mHeld[i] = held;
                mElements[i]->SetClass("held", held);
            }
            if (opacity != mOpacity) {
                mElements[i]->SetProperty(Rml::PropertyId::Opacity,
                                          Rml::Property(static_cast<float>(opacity) / 100.0f, Rml::Unit::NUMBER));
            }
        }
        mOpacity = opacity;
    }

protected:
    bool handle_nav_command(Rml::Event&, ui::NavCommand) override { return false; }

private:
    static void set_px(Rml::Element* element, Rml::PropertyId id, float px) {
        element->SetProperty(id, Rml::Property(px, Rml::Unit::PX));
    }

    void place(size_t i, const Circle& at) {
        if (at == mPlaced[i]) {
            return;
        }
        if (at.r != mPlaced[i].r) {
            set_px(mElements[i], Rml::PropertyId::Width, at.r * 2.0f);
            set_px(mElements[i], Rml::PropertyId::Height, at.r * 2.0f);
            set_px(mElements[i], Rml::PropertyId::LineHeight, at.r * 2.0f);
            set_px(mElements[i], Rml::PropertyId::FontSize, std::max(at.r * 0.8f, 8.0f));
        }
        set_px(mElements[i], Rml::PropertyId::Left, at.x - at.r);
        set_px(mElements[i], Rml::PropertyId::Top, at.y - at.r);
        mPlaced[i] = at;
    }

    void place_knob(size_t i, float r, float dx, float dy) {
        const Circle at{r * (1.0f + dx * 0.6f), r * (1.0f + dy * 0.6f), r * 0.48f};
        if (at == mKnobAt[i]) {
            return;
        }
        mKnobAt[i] = at;
        set_px(mKnobs[i], Rml::PropertyId::Width, at.r * 2.0f);
        set_px(mKnobs[i], Rml::PropertyId::Height, at.r * 2.0f);
        set_px(mKnobs[i], Rml::PropertyId::Left, at.x - at.r);
        set_px(mKnobs[i], Rml::PropertyId::Top, at.y - at.r);
    }

    std::array<Rml::Element*, kControlCount> mElements{};
    std::array<Rml::Element*, 2> mKnobs{};
    std::array<Circle, kControlCount> mPlaced{};
    std::array<Circle, 2> mKnobAt{};
    std::array<bool, kControlCount> mHeld{};
    int mOpacity = -1;
    bool mUp     = false;
};

// ----------------------------------------------------------------------------------- test hook

void run_test_script() {
    struct Step {
        Uint64 at;
        char action;
        unsigned id;
        float x, y;
    };
    static std::vector<Step> steps = [] {
        std::vector<Step> out;
        const char* env = std::getenv("MPPM_TOUCH_TEST");
        std::string_view rest = env != nullptr ? env : "";
        while (!rest.empty()) {
            const size_t end = rest.find(';');
            const std::string item(rest.substr(0, end));
            rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
            unsigned long long ms = 0;
            Step step{};
            const int n = std::sscanf(item.c_str(), "%llu:%c%u,%f,%f", &ms, &step.action, &step.id, &step.x, &step.y);
            step.at     = ms;
            if (n == 5 || (n == 3 && step.action == 'u')) {
                out.push_back(step);
            } else if (!item.empty()) {
                std::fprintf(stderr, "mppm: test: MPPM_TOUCH_TEST item '%s' ignored\n", item.c_str());
            }
        }
        return out;
    }();
    static Uint64 startedAt = 0;
    static size_t next      = 0;
    if (next >= steps.size()) {
        return;
    }
    if (!sTest) {
        sTest = true;
        set_touch_mode(true);
    }
    if (startedAt == 0) {
        if (!shown()) {
            return;
        }
        startedAt = SDL_GetTicks();
    }
    SDL_Window* window = aurora::window::get_sdl_window();
    for (; next < steps.size() && SDL_GetTicks() - startedAt >= steps[next].at; ++next) {
        const Step& step = steps[next];
        SDL_Event event{};
        event.type             = step.action == 'd'   ? SDL_EVENT_FINGER_DOWN
                                 : step.action == 'm' ? SDL_EVENT_FINGER_MOTION
                                                      : SDL_EVENT_FINGER_UP;
        event.tfinger.touchID  = 1;
        event.tfinger.fingerID = step.id;
        event.tfinger.x        = step.x;
        event.tfinger.y        = step.y;
        event.tfinger.windowID = window != nullptr ? SDL_GetWindowID(window) : 0;
        SDL_PushEvent(&event);
    }
}

} // namespace

void install() {
#ifdef __ANDROID__
    sTouchMode = true; // a phone on its own: there before the first touch. SDL_EVENT_GAMEPAD_ADDED ends it
#endif
    ui::push_document(std::make_unique<TouchDocument>(), false, true); // it shows itself (update)
}

void before_events() { sBatchMenu = launcher_menu_up(); }

bool handle_event(const SDL_Event& event) {
    watch_other_devices(event);
    switch (event.type) {
    case SDL_EVENT_FINGER_DOWN: {
        if (!is_touchscreen(event.tfinger.touchID)) {
            return false;
        }
        if (!sTouchMode) {
            set_touch_mode(true); // brings the controls up; this finger did not aim at one
            return false;
        }
        if (!active() || !takes_fingers()) {
            return false;
        }
        refresh_layout();
        const float x = event.tfinger.x * sLayout.width;
        const float y = event.tfinger.y * sLayout.height;
        if (sFingers.down(event.tfinger.fingerID, x, y, sLayout, !sGameMenu) == Control::None) {
            return false;
        }
        publish();
        return true;
    }
    case SDL_EVENT_FINGER_MOTION:
        if (!sFingers.move(event.tfinger.fingerID, event.tfinger.x * sLayout.width, event.tfinger.y * sLayout.height)) {
            return false;
        }
        publish();
        return true;
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED: {
        const Control control = sFingers.up(event.tfinger.fingerID);
        if (control == Control::None) {
            return false;
        }
        publish();
        if (control == Control::Menu && event.type == SDL_EVENT_FINGER_UP) {
            ui::input::press_menu_key();
        }
        return true;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        // SDL sends the first finger as a mouse too, ahead of its finger event.
        if (event.button.which != SDL_TOUCH_MOUSEID) {
            return false;
        }
        sMouseControl = false;
        SDL_Window* window = aurora::window::get_sdl_window();
        int w = 0, h = 0;
        // Also for the touch that brings the controls up: it must not click under the one it lands on.
        if (window == nullptr || !settings().input.touchControls.get() || !takes_fingers() || !SDL_GetWindowSize(window, &w, &h) || w <= 0 || h <= 0) {
            return false;
        }
        refresh_layout();
        sMouseControl = hit(sLayout, event.button.x / static_cast<float>(w) * sLayout.width,
                            event.button.y / static_cast<float>(h) * sLayout.height, !sGameMenu) != Control::None;
        return sMouseControl;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        sFingers.reset();
        publish();
        return false;
    default:
        return false;
    }
}

void update() {
    run_test_script();
    if (shown()) {
        refresh_layout();
    } else {
        sFingers.reset(); // a finger held while a menu opens is not held when it closes
    }
    publish();
}

void after_pad_read(bool menu) {
    sGameMenu = menu;
    sFingers.after_read();
    const float drag = sFingers.take_drag();
    if (menu || !shown() || sLayout.height <= 0.0f) {
        sTurn = 0.0f;
    } else {
        const float speed = static_cast<float>(settings().input.touchCameraSpeed.get()) / 100.0f;
        sTurn += drag / sLayout.height * kTurnPerHeight * speed;
    }
    publish();
}

bool active() { return sTouchMode && settings().input.touchControls.get(); }

bool owns_pointer() { return sMouseControl; }

} // namespace mppm::touch

extern "C" int p2_host_camera_look(void) { return p2look::take(mppm::touch::sTurn); }
