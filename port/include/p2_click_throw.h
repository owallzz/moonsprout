// Left click throws (input.clickThrow, docs/launcher/SETTINGS.md 4). While the captains are in play,
// the left mouse button is another A button for the mouse player, next to the key their keyboard
// layout binds to A: hold it to pick a Pikmin up, let go to throw.
//
// The click travels as pad input, added before the netplay exchange, so online games and replays see
// an ordinary button press. It is A only for a press that began in play: menus have their own clicks
// (port/include/p2_menu_mouse.h), and the click that closes a menu must not throw afterwards.
#pragma once

#ifdef __cplusplus
namespace p2click {

constexpr int kQuietReads = 10; // pad reads (1/3 s) a click is ignored after a menu or a cutscene

// The left button between pad reads: press() and release() from the window's events, step() once per
// pad read.
struct Clicker {
    bool down  = false; // the button is held
    bool fresh = false; // it went down since the last read that used it
    bool live  = false; // the press the game is being told about
    int quiet  = 0;

    void press()
    {
        down  = true;
        fresh = true;
    }
    void release() { down = false; }
    // The mouse went to someone else (a launcher window, another app): the press is over.
    void drop() { down = fresh = live = false; }

    // play: the captains are in play. Returns whether A is held this read.
    bool step(bool play)
    {
        if (!play || quiet > 0) {
            quiet = play ? quiet - 1 : kQuietReads;
            fresh = live = false; // a button still held does not turn into a throw later
            return false;
        }
        if (fresh) {
            if (live) {
                live = false; // let go and pressed again between two reads: show the gap first
                return false;
            }
            fresh = false;
            live  = true; // at least one read, also for a click shorter than a read
            return true;
        }
        live = live && down;
        return live;
    }
};

} // namespace p2click
#endif

#ifdef __cplusplus
extern "C" {
#endif

struct PADStatus;

// Host side, port/launcher/click_throw_host.cpp, once per pad read: 1 while a left click holds A.
// port: the mouse player's; a left button its keyboard layout binds keeps that binding instead.
int p2_host_click_throw(int port, int play);

#ifdef __cplusplus
}
#endif
