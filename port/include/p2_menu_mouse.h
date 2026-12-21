// Mouse in the game's own menus (input.menuPointer, docs/launcher/SETTINGS.md 4). Hovering an
// option selects it, a left click picks it, a right click backs out and the wheel moves up and
// down. Controllers and keys work exactly as before.
//
// The mouse never touches a menu directly. It travels as pad input of the port that reads the menu,
// so replays see ordinary button presses (it is off in online games, whose input delay would make
// a walk overshoot):
//
//   - Menus that list their options report them (p2_game_menu_mouse_items, from og::Screen::MenuMgr
//     and the title menu): their panes' rectangles and the current selection. While the mouse moves
//     over another option, the next pad reads press Up / Down / Left / Right toward it, one step
//     every other read, until the menu's own selection gets there. A left click over an option
//     first walks there, then presses A; a left click beside the options does nothing.
//   - Any other menu screen (message boxes, results, the Piklopedia, the world map) gets A for a
//     left click, so a click moves the text on like the button does.
//   - A right click presses B, and a wheel notch Up or Down, in every menu screen.
//
// Hovering only acts when the mouse moves, so a resting pointer never fights the keys or a
// controller. Nothing is pressed while the captains are in play (pointer aim has the mouse then).
#pragma once

#ifdef __cplusplus
#include <cmath>

namespace p2menumouse {

constexpr int kMaxItems   = 16;
constexpr float kFrameW   = 608.0f; // the game's 2D frame (System fbWidth x efbHeight)
constexpr float kFrameH   = 448.0f;
constexpr int kStuckLimit = 3;   // presses that did not move the selection before a walk gives up
constexpr int kClickWait  = 120; // pad reads a click waits for the walk to reach its option
constexpr int kQuietReads = 20;  // reads the mouse is ignored after a list menu closes

struct Rect {
    float x0, y0, x1, y1; // x0 <= x1, y0 <= y1, 2D units, +Y down
};

enum class Dir { None, Up, Down, Left, Right };

// The pointer (fx, fy: fraction of the picture, +Y down) in 2D units. The visible 2D range is
// minX..maxX wide (p2_wide_min_x / p2_wide_max_x: 0..608 without widescreen) and 0..448 high.
inline float to_2d_x(float fx, float minX, float maxX) { return minX + fx * (maxX - minX); }
inline float to_2d_y(float fy) { return fy * kFrameH; }

// The rectangle spanned by two opposite corners, in any order.
inline Rect rect_from(float ax, float ay, float bx, float by)
{
    return {std::fmin(ax, bx), std::fmin(ay, by), std::fmax(ax, bx), std::fmax(ay, by)};
}

inline Rect rect_union(const Rect& a, const Rect& b)
{
    return {std::fmin(a.x0, b.x0), std::fmin(a.y0, b.y0), std::fmax(a.x1, b.x1), std::fmax(a.y1, b.y1)};
}

inline bool usable(const Rect& r) { return r.x1 > r.x0 && r.y1 > r.y0; }

// A rectangle of size w x h centred on r's centre.
inline Rect rect_around(const Rect& r, float w, float h)
{
    const float cx = (r.x0 + r.x1) * 0.5f;
    const float cy = (r.y0 + r.y1) * 0.5f;
    return {cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f};
}

// Neighbouring options whose rectangles overlap (text boxes are often taller than the row
// spacing) are cut apart halfway between their centres, along the axis the centres are farther
// apart on, so every point belongs to the option nearest it.
inline void separate(Rect* rects, int count)
{
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            Rect& a = rects[i];
            Rect& b = rects[j];
            if (!usable(a) || !usable(b) || a.x1 <= b.x0 || b.x1 <= a.x0 || a.y1 <= b.y0 || b.y1 <= a.y0) {
                continue;
            }
            const float acx = (a.x0 + a.x1) * 0.5f, acy = (a.y0 + a.y1) * 0.5f;
            const float bcx = (b.x0 + b.x1) * 0.5f, bcy = (b.y0 + b.y1) * 0.5f;
            if (std::fabs(bcx - acx) > std::fabs(bcy - acy)) {
                const float mid = (acx + bcx) * 0.5f;
                if (acx < bcx) {
                    a.x1 = std::fmin(a.x1, mid);
                    b.x0 = std::fmax(b.x0, mid);
                } else {
                    b.x1 = std::fmin(b.x1, mid);
                    a.x0 = std::fmax(a.x0, mid);
                }
            } else {
                const float mid = (acy + bcy) * 0.5f;
                if (acy < bcy) {
                    a.y1 = std::fmin(a.y1, mid);
                    b.y0 = std::fmax(b.y0, mid);
                } else {
                    b.y1 = std::fmin(b.y1, mid);
                    a.y0 = std::fmax(a.y0, mid);
                }
            }
        }
    }
}

// The option under (x, y), or -1. Rectangles with no area (hidden options) never match.
inline int hit(const Rect* rects, int count, float x, float y)
{
    for (int i = 0; i < count; ++i) {
        const Rect& r = rects[i];
        if (usable(r) && x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1) {
            return i;
        }
    }
    return -1;
}

// The press that moves a selection from `from` toward `to`: along the axis the two centres are
// farther apart on (a row of two is Left / Right, a column is Up / Down).
inline Dir opposite(Dir d)
{
    switch (d) {
    case Dir::Up:
        return Dir::Down;
    case Dir::Down:
        return Dir::Up;
    case Dir::Left:
        return Dir::Right;
    case Dir::Right:
        return Dir::Left;
    default:
        return Dir::None;
    }
}

inline Dir step_toward(const Rect& from, const Rect& to)
{
    const float dx = (to.x0 + to.x1) * 0.5f - (from.x0 + from.x1) * 0.5f;
    const float dy = (to.y0 + to.y1) * 0.5f - (from.y0 + from.y1) * 0.5f;
    if (dx == 0.0f && dy == 0.0f) {
        return Dir::None;
    }
    if (std::fabs(dx) > std::fabs(dy)) {
        return dx > 0.0f ? Dir::Right : Dir::Left;
    }
    return dy > 0.0f ? Dir::Down : Dir::Up;
}

// One pad read's worth of mouse and menu state.
struct Frame {
    bool menu    = false; // a menu screen is up (p2_game_pad_menu_layout's test)
    bool pointer = false; // the pointer is over the picture and counts (the host's checks)
    bool moved   = false; // and it moved since the last read
    int left     = 0;     // left clicks since the last read
    int right    = 0;     // right clicks
    int wheel    = 0;     // wheel notches, + away from the user (up)
    // The options a menu reported since the last read (count 0: none, or not that kind of menu).
    const Rect* rects = nullptr;
    int count         = 0;
    int current       = -1; // the menu's selection
    int hovered       = -1; // hit(rects, count, pointer); -1 without a pointer
};

// What to press on the mouse player's port this read.
struct Press {
    bool a  = false;
    bool b  = false;
    Dir dir = Dir::None;
    bool any() const { return a || b || dir != Dir::None; }
};

// The per-player state between reads. At most one press per read, and every press is followed by
// a read with nothing pressed, so the game sees a fresh button-down edge each time.
struct Nav {
    int target    = -1; // the option the pointer asked for, until the selection gets there
    int clickWait = 0;  // > 0: press A once the selection reaches target
    bool pendingB = false;
    int wheel     = 0;  // notches still to press
    int stuck     = 0;
    int lastCurrent = -1; // the selection when the last direction was pressed
    bool walked     = false;
    Dir lastDir     = Dir::None;
    bool gap        = false;
    bool pendingA   = false; // a click in a menu without options: A
    bool hadItems   = false; // the last read had a list menu
    int quiet       = 0;     // reads to ignore the mouse after a list menu closes
    int bQuiet      = 0;     // reads to ignore right clicks after a B

    void reset() { *this = Nav{}; }

    Press step(const Frame& f)
    {
        if (!f.menu) {
            reset();
            return {};
        }
        const bool items = f.count > 0 && f.rects != nullptr;
        if (hadItems && !items) {
            // A list menu just closed (an option was chosen, or it was backed out of): what is
            // still queued was meant for it, and a second click of a double click must not
            // confirm whatever opens next.
            pendingB = false;
            pendingA = false;
            wheel     = 0;
            bQuiet    = 0; // quiet already covers it
            target    = -1;
            clickWait = 0;
            walked    = false;
            quiet     = kQuietReads;
        }
        hadItems = items;
        if (quiet > 0) {
            --quiet;
            gap = false;
            return {};
        }
        if (bQuiet > 0) {
            --bQuiet; // a double right click backs out once: the second B would leave the parent too
        } else {
            pendingB = pendingB || f.right > 0;
        }
        wheel += f.wheel;
        if (wheel > 3) {
            wheel = 3; // a fast spin moves a few options, not a whole list a second later
        } else if (wheel < -3) {
            wheel = -3;
        }

        if (!items) {
            target    = -1;
            clickWait = 0;
            pendingA  = pendingA || f.left > 0;
        } else {
            pendingA = false;
            if (target >= f.count) {
                target    = -1;
                clickWait = 0;
            }
            if (f.left > 0 && f.hovered >= 0) {
                set_target(f.hovered);
                clickWait = kClickWait;
            } else if (f.moved && f.hovered >= 0 && f.hovered != target) {
                set_target(f.hovered);
                clickWait = 0;
            }
            if (clickWait > 0 && --clickWait == 0) {
                target = -1; // the walk never got there
            }
        }

        if (gap) {
            gap = false;
            return {};
        }
        Press out;
        if (pendingB) {
            pendingB = false;
            bQuiet   = kQuietReads;
            out.b    = true;
        } else if (pendingA) {
            pendingA = false;
            out.a    = true;
        } else if (items && target >= 0) {
            if (target == f.current) {
                out.a     = clickWait > 0;
                target    = -1;
                clickWait = 0;
                walked    = false;
            } else if (f.current >= 0 && f.current < f.count && usable(f.rects[f.current]) && usable(f.rects[target])) {
                if (walked && f.current == lastCurrent) {
                    ++stuck;
                } else {
                    stuck = 0;
                }
                const Dir dir = step_toward(f.rects[f.current], f.rects[target]);
                // Stuck, or stepped past it (the menu skips that option): it cannot be selected.
                if (stuck >= kStuckLimit || dir == Dir::None || (walked && dir == opposite(lastDir))) {
                    target    = -1;
                    clickWait = 0;
                    walked    = false;
                } else {
                    out.dir     = dir;
                    lastDir     = dir;
                    lastCurrent = f.current;
                    walked      = true;
                }
            } else {
                target    = -1;
                clickWait = 0;
            }
        }
        if (!out.any() && wheel != 0) {
            out.dir = wheel > 0 ? Dir::Up : Dir::Down;
            wheel += wheel > 0 ? -1 : 1;
        }
        gap = out.any();
        return out;
    }

private:
    void set_target(int index)
    {
        if (index != target) {
            stuck  = 0;
            walked = false;
        }
        target = index;
    }
};

} // namespace p2menumouse
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct PADStatus;
struct J2DPane;

// Host side, port/launcher/menu_mouse_host.cpp, once per pad read. Fills the mouse state for menus
// and returns 1 when the setting is on; 0 leaves every field 0. port: the pad port the presses go
// to (a mouse button its keyboard layout binds keeps that binding instead). pointer: 1 when the window has
// focus, no launcher window is open, the mouse is over the picture and has moved there since the
// window got focus (then *fx, *fy are its position as a fraction of the picture, +Y down). Clicks
// and wheel notches are counted since the last call, only while the game had the mouse.
struct P2MenuMouse {
    int pointer;
    int moved;
    float fx, fy;
    int left, right, wheel;
    int testButtons; // MPPM_MENU_MOUSE_TEST only: PAD_BUTTON_* bits its script presses this read
};
int p2_host_menu_mouse(int port, struct P2MenuMouse* out);

// Game side, port/game/menu_mouse.cpp. A menu with a list of options calls this from its update
// while its cursor is live: option i covers panes[i] and, when given, labels[i] and labels2[i] (its
// text boxes); a hidden panes[i] makes it unpointable. current: the selected option. Kept until
// the next pad read.
void p2_game_menu_mouse_items(struct J2DPane* const* panes, struct J2DPane* const* labels, struct J2DPane* const* labels2,
                              int count, int current);

// Game side, from p2_game_pad_menu_layout after the Menu Buttons remap (so A is the game's A):
// adds the mouse's presses to status[port], the port that reads the menu on screen. menu: a menu
// screen is up. Off in online play: its input delay would make the walk overshoot.
void p2_game_menu_mouse(struct PADStatus* status, int menu, int port);

#ifdef __cplusplus
}
#endif
