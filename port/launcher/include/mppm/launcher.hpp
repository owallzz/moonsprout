#pragma once
// The launcher: the start menu shown before the game (disc selection, settings, update check) and
// the in-game menu. Ordinary host C++ built on RmlUi through Aurora; the game reaches it only
// through this header (port/main.cpp) and the C hooks in p2_host.h.
//
// Boot flow (docs/launcher/README.md 3), decided by boot_mode() once init() has run:
//
//   disc known, Skip Start Menu (MPPM_SKIP_LAUNCHER) or --play      -> Direct
//   no disc known                                                 -> StandaloneMenu
//   disc on the command line / MPPM_DISC                          -> LiveMenu
//   disc remembered, Live Start Menu on (and the scene available) -> LiveMenu
//   disc remembered, Live Start Menu off                          -> StandaloneMenu
//
// MPPM_FORCE_LAUNCHER=1 or --launcher show the start menu even when Skip Start Menu is on.

#include <aurora/aurora.h>

#include <string>

union SDL_Event;
struct AuroraEvent;

namespace mppm::launcher {

// Parses the command line (disc, --cvar key=value, --play, --launcher), loads the settings file,
// applies the --cvar and MPPM_* overrides, mirrors game-facing values into gP2Config and fills
// the AuroraConfig fields that must be known before aurora_initialize (window, backend, MSAA,
// vsync...). Call first.
void preinit(AuroraConfig& config, int argc, char** argv);

// After aurora_initialize: fonts, stylesheets, video state, runtime setting hooks.
bool init(const AuroraInfo& info);

// Right before aurora_update() polls SDL: Aurora hands every event to the launcher's UI first, so
// state that must be seen as it was before this batch (is a launcher window up?) is taken here.
void before_events();

// Every SDL event Aurora reports (AURORA_SDL_EVENT).
void handle_event(const SDL_Event& event);

// Aurora's own events other than AURORA_SDL_EVENT and AURORA_EXIT (window resized, ...).
void handle_aurora_event(const AuroraEvent& event);

// Once per presented frame, after aurora_begin_frame succeeded (main/game thread).
void update();

// Shows the window now if it is still hidden (startHidden waits for the start menu's first frame).
// For a loop that presents frames before any start menu exists (the shader warm-up, port/main.cpp):
// a hidden window never begins a frame.
void show_window();

enum class BootMode {
    Direct,         // boot the game now; no start menu
    LiveMenu,       // boot behind the start menu (live scene); Play runs the take-off
    StandaloneMenu, // run the start menu on its own; the game boots when Play is pressed
};

// How this run starts (see the table above). Valid after init().
BootMode boot_mode();

// The disc to boot: a command-line/env path, or the remembered one if it still looks like a
// Pikmin 2 disc. Empty when the user has to pick one in the start menu.
std::string startup_disc();

// The disc is open (port/main.cpp, after aurora_dvd_open) and the game boots next: loads its HD
// texture pack, if any (texture_packs.hpp), and enters the speedrun kit's boot-time modes
// (speedrun.hpp).
void on_disc_opened(const std::string& discPath);

// LiveMenu: shows the start menu over the booting game and arms the scene bridge (the scene runs
// parked while Live Start Menu is off). After run_standalone_menu returned keepMenu it reuses that
// menu. Call after the disc is open and before p2_game_main.
void show_prelaunch();

// StandaloneMenu: runs the start menu on its own until the player starts the game. `frame` must
// pump events and present one frame (it returns false when the app is quitting).
struct StandaloneResult {
    std::string disc;      // the disc to boot; empty when the user quit
    bool keepMenu = false; // a usable disc with Live Start Menu on: boot as LiveMenu behind this same menu
};
StandaloneResult run_standalone_menu(bool (*frame)());

// True once, the first time it is asked, when this process was restarted from the in-game
// Multiplayer item (--multiplayer): the start menu then opens the Multiplayer window by itself.
bool take_open_multiplayer();

// The Multiplayer window opened over a running game hosts or joins only after a restart (a match
// starts from a fresh game): it hands its form over in the environment of the restarted process
// (set_multiplayer_handoff, then request_restart(RestartTarget::Multiplayer)), and the restarted
// window takes it once (take_multiplayer_handoff, "" when there is none) and goes on by itself.
void set_multiplayer_handoff(const std::string& json);
std::string take_multiplayer_handoff();

// Whether the start menu is up (it forces the window-filling aspect and sets gP2Config.launcherOpen).
bool prelaunch_open();

// Pause While Menu Is Open (game.pauseInMenu, SETTINGS 6): true while a launcher window is up over
// the running game and the setting is on. p2_host_present then keeps presenting frames itself
// (with the last game picture under the UI) and does not return to the game until it is false.
// Also fades the game's sound out while held. Call after update().
bool hold_game();

// tools.logFps: print the frame rate once a second (read per frame by p2_host_present).
bool log_fps();

// The Randomizer settings (GAMEPLAY > Randomizer, docs/RANDOMIZER.md), read once by
// port/rando/rando.cpp after the start menu.
struct RandoSettings {
    bool enabled = false;
    std::string seed;      // "" = pick one
    bool treasures = true;
    bool layouts = true;
    bool onions = false;
    std::string permalink; // "" = the options above
    bool race = false;     // locked by a race (presets.hpp): --rando and MPPM_RANDO don't count
};
RandoSettings rando_settings();

// Saves the seed the game picked for an empty rando.seed, so the next start (and the save file
// made with it) keeps the same randomized game.
void rando_store_seed(const std::string& seed);

void shutdown();

} // namespace mppm::launcher
