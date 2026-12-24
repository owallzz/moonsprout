#pragma once
// Touch controls (input.touchControls, docs/launcher/SETTINGS.md 4), the pure half: where each
// control sits, which control a finger lands on, and the pad state the held fingers add up to.
// No SDL, UI or settings here, so tests/touch_controls_test.cpp can run it disc-free. The host half
// is touch_controls.cpp.
//
// Lengths are in design units: 1/720 of the picture's height at 100% size, less when the controls
// would not fit (a narrow window, a large size).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace mppm::touch {

enum class Control : uint8_t { Stick, CStick, DPad, A, B, X, Y, Z, L, R, Start, Menu, Count, None = Count, Camera };
// Camera is not drawn and has no place in the layout: it is the free right side of the screen (hit).
constexpr size_t kControlCount = static_cast<size_t>(Control::Count);

// The PAD_* bits of dolphin/pad.h (touch_controls.cpp checks that they agree).
constexpr uint16_t kPadLeft = 0x0001, kPadRight = 0x0002, kPadDown = 0x0004, kPadUp = 0x0008;
constexpr uint16_t kPadZ = 0x0010, kPadR = 0x0020, kPadL = 0x0040;
constexpr uint16_t kPadA = 0x0100, kPadB = 0x0200, kPadX = 0x0400, kPadY = 0x0800, kPadStart = 0x1000;

struct Circle {
    float x = 0.0f;
    float y = 0.0f;
    float r = 0.0f;
    bool operator==(const Circle&) const = default;
};

struct Edges {
    float top = 0.0f, right = 0.0f, bottom = 0.0f, left = 0.0f;
    bool operator==(const Edges&) const = default;
};

struct Layout {
    std::array<Circle, kControlCount> controls{};
    float width  = 0.0f;
    float height = 0.0f;

    const Circle& operator[](Control c) const { return controls[static_cast<size_t>(c)]; }
    Circle& operator[](Control c) { return controls[static_cast<size_t>(c)]; }
    bool operator==(const Layout&) const = default;
};

// What the left and right groups need side by side, and what the right column needs in height.
constexpr float kNeedWidth  = 930.0f;
constexpr float kNeedHeight = 540.0f;

inline Layout make_layout(float width, float height, const Edges& safe, int sizePercent) {
    Layout out;
    out.width  = width;
    out.height = height;
    const float w = width - safe.left - safe.right;
    const float h = height - safe.top - safe.bottom;
    if (w <= 0.0f || h <= 0.0f) {
        return out;
    }
    const float u = std::min({height / 720.0f * static_cast<float>(sizePercent) / 100.0f, w / kNeedWidth, h / kNeedHeight});
    const float l = safe.left;
    const float r = width - safe.right;
    const float t = safe.top;
    const float b = height - safe.bottom;
    // Left thumb: move, with the sprays and Pikmin type (D-pad) beside it.
    out[Control::Stick] = {l + 170 * u, b - 180 * u, 110 * u};
    out[Control::DPad]  = {l + 380 * u, b - 100 * u, 76 * u};
    // Right thumb: the GameCube's cluster around a large A, and the C-stick (swarm) inside it.
    out[Control::A]      = {r - 190 * u, b - 190 * u, 70 * u};
    out[Control::B]      = {r - 330 * u, b - 110 * u, 54 * u};
    out[Control::X]      = {r - 64 * u, b - 262 * u, 48 * u};
    out[Control::Y]      = {r - 205 * u, b - 340 * u, 48 * u};
    out[Control::CStick] = {r - 372 * u, b - 290 * u, 72 * u};
    // Along the top: camera, launcher menu and pause.
    out[Control::L]     = {l + 80 * u, t + 80 * u, 44 * u};
    out[Control::Menu]  = {l + 195 * u, t + 64 * u, 32 * u};
    out[Control::Start] = {r - 310 * u, t + 64 * u, 32 * u};
    out[Control::Z]     = {r - 200 * u, t + 80 * u, 44 * u};
    out[Control::R]     = {r - 80 * u, t + 80 * u, 44 * u};
    return out;
}

// A finger may land a little outside a control: the nearest one, measured in its own radii, wins.
constexpr float kReach = 1.25f;

// `floating`: in play the free lower left of the screen is the stick too (it starts under the
// thumb), and the free right side turns the camera. In menus neither is, so an option there can be tapped.
inline Control hit(const Layout& layout, float x, float y, bool floating) {
    Control best = Control::None;
    float bestAt = kReach;
    for (size_t i = 0; i < kControlCount; ++i) {
        const Circle& c = layout.controls[i];
        if (c.r <= 0.0f) {
            continue;
        }
        const float at = std::hypot(x - c.x, y - c.y) / c.r;
        if (at <= bestAt) {
            bestAt = at;
            best   = static_cast<Control>(i);
        }
    }
    if (best == Control::None && floating && layout[Control::Stick].r > 0.0f && x < layout.width * 0.42f &&
        y > layout.height * 0.35f)
    {
        return Control::Stick;
    }
    if (best == Control::None && floating && layout[Control::A].r > 0.0f && x >= layout.width * 0.42f) {
        return Control::Camera;
    }
    return best;
}

struct Pad {
    uint16_t buttons = 0;
    int8_t stickX = 0, stickY = 0; // up and right are positive, as in PADStatus
    int8_t cX = 0, cY = 0;
    bool operator==(const Pad&) const = default;
};

inline uint16_t button_bit(Control c) {
    switch (c) {
    case Control::A: return kPadA;
    case Control::B: return kPadB;
    case Control::X: return kPadX;
    case Control::Y: return kPadY;
    case Control::Z: return kPadZ;
    case Control::L: return kPadL;
    case Control::R: return kPadR;
    case Control::Start: return kPadStart;
    default: return 0;
    }
}

// The fingers on the controls. Each keeps the control it landed on until it lifts.
class Fingers {
public:
    static constexpr size_t kMax = 10;

    // The control the finger took (None: it is not ours).
    Control down(uint64_t id, float x, float y, const Layout& layout, bool floating) {
        const Control control = hit(layout, x, y, floating);
        if (control == Control::None || find(id) != nullptr) {
            return Control::None;
        }
        if ((is_stick(control) || control == Control::Camera) && find(control) != nullptr) {
            return Control::None; // one thumb per stick, and one for the camera
        }
        for (Finger& f : mFingers) {
            if (f.control != Control::None) {
                continue;
            }
            if (control == Control::Camera) {
                f = {id, control, x, y, 0.0f, x, y};
                return control;
            }
            const Circle& c = layout[control];
            f = {id, control, c.x, c.y, c.r, x, y};
            if (control == Control::Stick && std::hypot(x - c.x, y - c.y) > c.r * kReach) {
                f.originX = x; // started in free space: the stick comes to the thumb
                f.originY = y;
            }
            follow(f);
            mLatched |= bits(f);
            return control;
        }
        return Control::None;
    }

    bool move(uint64_t id, float x, float y) {
        Finger* f = find(id);
        if (f == nullptr) {
            return false;
        }
        if (f->control == Control::Camera) {
            mDrag += x - f->x;
        }
        const uint16_t before = bits(*f);
        f->x = x;
        f->y = y;
        follow(*f);
        mLatched |= bits(*f) & ~before; // a new direction; what was held already needs no latch
        return true;
    }

    // The control the finger let go of.
    Control up(uint64_t id) {
        Finger* f = find(id);
        if (f == nullptr) {
            return Control::None;
        }
        const Control control = f->control;
        *f = {};
        return control;
    }

    void reset() {
        mFingers = {};
        mLatched = 0;
        mDrag    = 0.0f;
    }

    // How far the camera's thumb went to the right since the last call.
    float take_drag() {
        const float drag = mDrag;
        mDrag = 0.0f;
        return drag;
    }

    // A tap can start and end between two of the game's 30 Hz pad reads: its press stays in pad()
    // until a read has seen it.
    void after_read() { mLatched = 0; }

    Pad pad() const {
        Pad out;
        out.buttons = mLatched;
        for (const Finger& f : mFingers) {
            out.buttons |= bits(f);
            if (f.control == Control::Stick) {
                tilt(f, out.stickX, out.stickY);
            } else if (f.control == Control::CStick) {
                tilt(f, out.cX, out.cY);
            }
        }
        return out;
    }

    bool holds(Control c) const { return find(c) != nullptr; }

    // For drawing a held stick: where it is centred, and how far the thumb has pushed it (-1..1,
    // down positive). False while nobody holds it.
    bool stick(Control c, float& originX, float& originY, float& dx, float& dy) const {
        const Finger* f = find(c);
        if (f == nullptr || f->r <= 0.0f) {
            return false;
        }
        originX = f->originX;
        originY = f->originY;
        dx = (f->x - f->originX) / f->r;
        dy = (f->y - f->originY) / f->r;
        return true;
    }

private:
    struct Finger {
        uint64_t id = 0;
        Control control = Control::None;
        float originX = 0.0f, originY = 0.0f, r = 0.0f;
        float x = 0.0f, y = 0.0f;
    };

    static bool is_stick(Control c) { return c == Control::Stick || c == Control::CStick; }

    Finger* find(uint64_t id) {
        for (Finger& f : mFingers) {
            if (f.control != Control::None && f.id == id) {
                return &f;
            }
        }
        return nullptr;
    }
    const Finger* find(Control c) const {
        for (const Finger& f : mFingers) {
            if (f.control == c && c != Control::None) {
                return &f;
            }
        }
        return nullptr;
    }

    // A thumb that slides past the rim drags the stick along, so turning back responds at once.
    static void follow(Finger& f) {
        if (!is_stick(f.control)) {
            return;
        }
        const float dx = f.x - f.originX;
        const float dy = f.y - f.originY;
        const float d  = std::hypot(dx, dy);
        if (d > f.r && d > 0.0f) {
            f.originX = f.x - dx / d * f.r;
            f.originY = f.y - dy / d * f.r;
        }
    }

    static uint16_t bits(const Finger& f) {
        if (f.control != Control::DPad) {
            return button_bit(f.control);
        }
        const float dx = f.x - f.originX;
        const float dy = f.y - f.originY;
        if (std::hypot(dx, dy) < f.r * 0.25f) {
            return 0; // the middle is no direction
        }
        if (std::abs(dx) > std::abs(dy)) {
            return dx > 0.0f ? kPadRight : kPadLeft;
        }
        return dy > 0.0f ? kPadDown : kPadUp;
    }

    // PADClamp drops the first 15 on each axis and scales the rest up to 127 to the game's full tilt:
    // start where it starts and end at 127, so a diagonal reaches full speed too.
    static void tilt(const Finger& f, int8_t& outX, int8_t& outY) {
        const float dx = f.x - f.originX;
        const float dy = f.y - f.originY;
        const float d  = std::hypot(dx, dy);
        const float at = f.r > 0.0f ? std::min(d / f.r, 1.0f) : 0.0f;
        if (at < 0.1f) {
            return;
        }
        const float magnitude = 15.0f + (at - 0.1f) / 0.9f * 112.0f;
        outX = static_cast<int8_t>(std::lround(dx / d * magnitude));
        outY = static_cast<int8_t>(std::lround(-dy / d * magnitude));
    }

    std::array<Finger, kMax> mFingers{};
    uint16_t mLatched = 0;
    float mDrag = 0.0f;
};

} // namespace mppm::touch
