// Mouse in the game's own menus, game side (input.menuPointer; design in port/include/p2_menu_mouse.h).
// Menus report their options here; once per pad read the mouse player's clicks, wheel and hover
// become ordinary presses on that player's port, before the netplay exchange.
//
// Test hook: MPPM_MENU_MOUSE_LOG=1 prints each report's rectangles once per change and every press.

#include "JSystem/J2D/J2DPane.h"
#include "Dolphin/pad.h"

#include "p2_menu_mouse.h"
#include "p2_wide.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

using p2menumouse::Dir;

// The latest report (game code must not allocate here: fixed storage only).
p2menumouse::Rect sRects[p2menumouse::kMaxItems];
int sCount     = 0;
int sCurrent   = -1;
unsigned sStamp = 0; // sReads when reported
unsigned sReads = 0; // pad reads so far

p2menumouse::Nav sNav;
int sNavPort = -1;

bool log_on()
{
	static const bool on = [] {
		const char* env = std::getenv("MPPM_MENU_MOUSE_LOG");
		return env != nullptr && env[0] != '\0' && env[0] != '0';
	}();
	return on;
}

// Visible when the pane and every parent are shown.
bool shown(J2DPane* pane)
{
	for (J2DPane* p = pane; p != nullptr; p = p->getParentPane()) {
		if (!p->isVisible()) {
			return false;
		}
	}
	return true;
}

void press(PADStatus& pad, Dir dir)
{
	switch (dir) {
	case Dir::Up:
		pad.button |= PAD_BUTTON_UP;
		pad.stickY = 100;
		break;
	case Dir::Down:
		pad.button |= PAD_BUTTON_DOWN;
		pad.stickY = -100;
		break;
	case Dir::Left:
		pad.button |= PAD_BUTTON_LEFT;
		pad.stickX = -100;
		break;
	case Dir::Right:
		pad.button |= PAD_BUTTON_RIGHT;
		pad.stickX = 100;
		break;
	case Dir::None:
		break;
	}
}

const char* dir_name(Dir dir)
{
	switch (dir) {
	case Dir::Up:
		return "up";
	case Dir::Down:
		return "down";
	case Dir::Left:
		return "left";
	case Dir::Right:
		return "right";
	default:
		return "-";
	}
}

constexpr float kMinSize = 16.0f; // 2D units: smaller than this is an anchor, not something to point at

// Grows `r` by pane's on-screen rectangle (when it is shown).
void add_pane(p2menumouse::Rect& r, bool& any, J2DPane* pane)
{
	if (pane == nullptr || !shown(pane)) {
		return;
	}
	// The pane's global matrix is from its last draw: one frame old, which is fine here.
	const JGeometry::TVec3f a    = pane->getGlbVtx(GLBVTX_BtmLeft);
	const JGeometry::TVec3f b    = pane->getGlbVtx(GLBVTX_TopRight);
	const p2menumouse::Rect next = p2menumouse::rect_from(a.x, a.y, b.x, b.y);
	r                            = any ? p2menumouse::rect_union(r, next) : next;
	any                          = true;
}

} // namespace

extern "C" void p2_game_menu_mouse_items(J2DPane* const* panes, J2DPane* const* labels, J2DPane* const* labels2, int count,
                                         int current)
{
	if (panes == nullptr || count <= 0) {
		return;
	}
	if (count > p2menumouse::kMaxItems) {
		count = p2menumouse::kMaxItems;
	}
	const bool changed = count != sCount || current != sCurrent || sStamp + 1 != sReads;
	for (int i = 0; i < count; ++i) {
		p2menumouse::Rect r{0.0f, 0.0f, 0.0f, 0.0f};
		bool any = false;
		if (panes[i] == nullptr || shown(panes[i])) { // a hidden option's labels do not count either
			J2DPane* const label  = labels != nullptr ? labels[i] : nullptr;
			J2DPane* const label2 = labels2 != nullptr ? labels2[i] : nullptr;
			add_pane(r, any, panes[i]);
			add_pane(r, any, label);
			add_pane(r, any, label2);
			// An option whose pane is only an anchor (the pause menu's is a few units wide) and whose
			// text box is hidden (drawn through another pane): the text box's size around the anchor.
			if (any && (r.x1 - r.x0 < kMinSize || r.y1 - r.y0 < kMinSize)) {
				J2DPane* const sized = label != nullptr ? label : label2;
				if (sized != nullptr && sized->getWidth() > kMinSize && sized->getHeight() > kMinSize) {
					r = p2menumouse::rect_around(r, sized->getWidth(), sized->getHeight());
				}
			}
		}
		sRects[i] = r;
	}
	p2menumouse::separate(sRects, count);
	if (changed && log_on()) {
		std::printf("mppm: menu-mouse: %d items, current %d\n", count, current);
		for (int i = 0; i < count; ++i) {
			std::printf("mppm: menu-mouse:   item %d rect %.1f,%.1f..%.1f,%.1f\n", i, sRects[i].x0, sRects[i].y0, sRects[i].x1,
			            sRects[i].y1);
		}
		std::fflush(stdout); // a run cut off by its timeout keeps its log
	}
	sCount   = count;
	sCurrent = current;
	sStamp   = sReads;
}

extern "C" void p2_game_menu_mouse(PADStatus* status, int menu, int port)
{
	const bool reported = sStamp == sReads && sCount > 0;
	++sReads;
	// Online, local input reaches the game a few ticks late (the lockstep delay), so the walk would
	// press again before its first step showed and overshoot; and a menu may be the other peer's.
	const bool online = p2_net_online() != 0;
	if (port < 0 || port >= PAD_MAX_CONTROLLERS) {
		port = 0;
	}
	P2MenuMouse mouse{};
	const bool on = p2_host_menu_mouse(port, &mouse) != 0; // called either way: it drains the clicks
	if (!on || online) {
		sNav.reset();
		return;
	}
	if (port != sNavPort) {
		sNav.reset();
		sNavPort = port;
	}

	p2menumouse::Frame f;
	f.menu    = menu != 0;
	f.pointer = mouse.pointer != 0;
	f.moved   = mouse.pointer != 0 && mouse.moved != 0;
	f.left    = mouse.pointer != 0 ? mouse.left : 0; // a click off the picture is not for the game
	f.right   = mouse.right;
	f.wheel   = mouse.wheel;
	if (reported) {
		f.rects   = sRects;
		f.count   = sCount;
		f.current = sCurrent;
		if (f.pointer) {
			const float x = p2menumouse::to_2d_x(mouse.fx, p2_wide_min_x(), p2_wide_max_x());
			const float y = p2menumouse::to_2d_y(mouse.fy);
			f.hovered     = p2menumouse::hit(sRects, sCount, x, y);
		}
	}

	if (mouse.testButtons != 0 && status[port].err == PAD_ERR_NONE) {
		status[port].button |= static_cast<u16>(mouse.testButtons);
		if (log_on()) {
			std::printf("mppm: menu-mouse: read %u port %d test buttons 0x%x\n", sReads, port, mouse.testButtons);
			std::fflush(stdout); // a run cut off by its timeout keeps its log
		}
	}

	const p2menumouse::Press out = sNav.step(f);
	if (!out.any()) {
		return;
	}
	PADStatus& pad = status[port];
	if (pad.err != PAD_ERR_NONE) {
		if (log_on()) {
			std::printf("mppm: menu-mouse: read %u port %d has no pad (err %d), press dropped\n", sReads, port, pad.err);
			std::fflush(stdout); // a run cut off by its timeout keeps its log
		}
		return; // nobody on that port (the game reads no buttons from it)
	}
	if (out.a) {
		pad.button |= PAD_BUTTON_A;
	}
	if (out.b) {
		pad.button |= PAD_BUTTON_B;
	}
	press(pad, out.dir);
	if (log_on()) {
		std::printf("mppm: menu-mouse: read %u port %d press%s%s %s (current %d, hovered %d, items %d)\n", sReads, port,
		            out.a ? " A" : "", out.b ? " B" : "", dir_name(out.dir), f.current, f.hovered, f.count);
		std::fflush(stdout); // a run cut off by its timeout keeps its log
	}
}
