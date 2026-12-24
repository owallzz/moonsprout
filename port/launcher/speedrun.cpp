#include "speedrun.hpp"

#include "card_image.hpp"
#include "livesplit.hpp"
#include "seed.hpp"

#include "p2_data_dir.hpp"
#include "restart.hpp"
#include "settings.hpp"
#include "ui/ui.hpp"

#include <aurora/lib/window.hpp>
#include <borealis/io.hpp>
#include <fmt/format.h>
#include <mppm/launcher.hpp>
#include <nlohmann/json.hpp>
#include <dolphin/card.h>
#include <p2_config.h>
#include <p2_host.h>
#include <p2_net.h>

#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>

namespace mppm::speedrun {
namespace {

namespace fs = std::filesystem;

Timer sTimer;
bool sLoaded = false;
std::string sBestFile;  // the personal best file sTimer.best() came from
Ms sClock = 0;          // the run clock, ms
uint64_t sLastNs = 0;   // SDL ticks at the previous update
bool sLastCounted = false;
bool sVanilla = false;  // Vanilla Rules mode entered at this boot

// The set seed for the DVD thread (p2_host_cave_seed): bit 32 set when a seed is on, the low 32
// bits the seed. Written by the observer of interface.speedrunSeed (UI or game thread).
std::atomic<uint64_t> sCaveSeed{0};
borealis::config::Connection sSeedConnection;

std::optional<seed::Seed> set_seed() {
    return seed::parse(settings().interface.speedrunSeed.get());
}

fs::path data_path() {
    const std::string& dir = mppm::data_dir_utf8();
    return dir.empty() ? fs::path(".") : borealis::io::fs_path_from_utf8(dir);
}

// The personal best file of the run being timed (sBestFile, see has_best).
fs::path best_path() {
    return data_path() / borealis::io::fs_path_from_utf8(sBestFile);
}

Best load_best() {
    Best best;
    std::ifstream in(best_path(), std::ios::binary);
    if (!in) {
        return best;
    }
    try {
        const nlohmann::json j = nlohmann::json::parse(in);
        const auto& b = j.at("best");
        best.total = b.at("total").get<Ms>();
        for (const auto& [name, ms] : b.at("splits").items()) {
            best.splits[name] = ms.get<Ms>();
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "speedrun: ignoring %s: %s\n", best_path().string().c_str(), e.what());
        return {};
    }
    return best;
}

void save_best(const Best& best) {
    nlohmann::json splits = nlohmann::json::object();
    for (const auto& [name, ms] : best.splits) {
        splits[name] = ms;
    }
    const nlohmann::json j = {{"version", 1}, {"best", {{"total", best.total}, {"splits", splits}}}};
    // Written beside and renamed over, so a crash mid-write never loses the old best.
    const fs::path path = best_path();
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            std::fprintf(stderr, "speedrun: cannot write %s\n", tmp.string().c_str());
            return;
        }
        out << j.dump(2) << '\n';
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        std::fprintf(stderr, "speedrun: cannot save %s: %s\n", path.string().c_str(), ec.message().c_str());
    }
}

bool cheats_active() {
    const auto& c = settings().cheat;
    return c.unlockChallenge.modified() || c.daySpeed.modified() || c.sunsetOnDayOne.modified() ||
           c.invincibleCaptains.modified() || c.infiniteSprays.modified() || c.pikminLimit.modified() ||
           settings().game.fastForward.get();
}

// Whether this frame's time belongs to the run: not while the port holds the game behind its menu,
// and not while Pause in Background has frozen it (the frame after focus returns carries the
// whole gap, so it is the previous frame's state that decides).
bool counting() {
    if (launcher::hold_game()) {
        return false;
    }
    if (settings().game.pauseInBackground.get()) {
        SDL_Window* window = aurora::window::get_sdl_window();
        if (window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) == 0) {
            return false;
        }
    }
    return true;
}

} // namespace

bool enabled() {
    return settings().interface.speedrunTimer.get();
}

const Timer& timer() {
    return sTimer;
}

Ms now() {
    return sClock;
}

std::string best_file_name() {
    // Before the game boots (the start menu) the mode the next boot enters; after, the one it did.
    const bool vanilla = sVanilla || (!launcher::game_booted() &&
                                         settings().interface.speedrunVanilla.get() && !p2_net_active());
    if (vanilla) {
        return "speedrun-vanilla.json";
    }
    if (const auto seed = set_seed()) {
        return fmt::format("speedrun-seed-{:08X}.json", *seed);
    }
    return "speedrun.json";
}

bool has_best() {
    // A different kind of run (the set seed changed) has a best of its own, but a run being timed
    // keeps the one it started with, so it can never become the best of a seed it was not played on.
    const Phase phase = sTimer.phase();
    const bool timing = phase == Phase::Pending || phase == Phase::Running;
    if (!sLoaded || (!timing && best_file_name() != sBestFile)) {
        sBestFile = best_file_name();
        sTimer.set_best(load_best());
        sLoaded = true;
    }
    return !sTimer.best().empty();
}

bool clear_best() {
    has_best(); // settles sBestFile: the file in use
    sTimer.set_best({});
    sLoaded = true;
    std::error_code ec;
    fs::remove(best_path(), ec);
    return !ec;
}

bool vanilla_mode() {
    return sVanilla;
}

std::string vanilla_card_dir_utf8() {
    const std::string& dir = mppm::data_dir_utf8();
    if (dir.empty()) {
        return "speedrun/";
    }
    return dir + (dir.back() == '/' || dir.back() == '\\' ? "" : "/") + "speedrun/";
}

void on_game_boot() {
    if (settings().interface.speedrunVanilla.get() && !p2_net_active()) {
        lock_speedrun_mode();
        sVanilla = true;
        sLoaded  = false; // the vanilla best
        std::fprintf(stderr, "speedrun: Vanilla Rules mode: gameplay settings locked, saves in %s\n",
            vanilla_card_dir_utf8().c_str());
    }
    // After the lock, so a seed Vanilla Rules switches off is never announced.
    if (!sSeedConnection) {
        sSeedConnection = settings().interface.speedrunSeed.observe([](const std::string& text) {
            const auto seed = seed::parse(text);
            sCaveSeed = seed ? (uint64_t{1} << 32 | *seed) : 0;
            if (seed) {
                std::fprintf(stderr, "speedrun: set seed %s for cave layouts\n", seed::format(*seed).c_str());
            }
        });
    }
}

void shutdown() {
    livesplit::shutdown();
}

void update() {
    const uint64_t ns = SDL_GetTicksNS();
    if (sLastNs != 0 && sLastCounted) {
        sClock += static_cast<Ms>((ns - sLastNs) / 1000000ull);
        // Keep the remainder: whole milliseconds per frame would drift by up to a frame's worth.
        sLastNs = ns - (ns - sLastNs) % 1000000ull;
    } else {
        sLastNs = ns;
    }
    sLastCounted = counting();

    if (!enabled() || !launcher::game_booted()) {
        livesplit::update(sTimer, sClock); // closes the connection when the timer is off
        return;
    }
    has_best(); // loads the personal best once (again when the kind of run changes)
    sTimer.set_cave_splits(settings().interface.speedrunCaveSplits.get());

    P2RunState state;
    p2_game_run_state(&state);
    Sample sample;
    sample.story = state.story != 0;
    sample.state = state.state;
    sample.day = state.day;
    sample.floor = state.floor;
    sample.debtPaid = state.debtPaid != 0;
    sTimer.update(sample, sClock, cheats_active());
    livesplit::update(sTimer, sClock);

    if (const auto better = sTimer.take_finish()) {
        const std::string total = format_time(sTimer.elapsed(sClock));
        if (*better) {
            save_best(sTimer.best());
            ui::push_toast({.type = "achievement", .title = "New personal best", .content = total});
        } else if (sTimer.cheated()) {
            ui::push_toast({.type = "info", .title = "Run finished", .content = total + " (cheats on: not a personal best)"});
        } else {
            const Ms behind = sTimer.elapsed(sClock) - sTimer.best().total;
            ui::push_toast({.type = "info", .title = "Run finished", .content = total + ", " + format_delta(behind) + " on your best"});
        }
    }
}

} // namespace mppm::speedrun

// ---- Game -> host (p2_host.h) ----

extern "C" int p2_host_cave_seed(const char* caveFile, int floor, unsigned int* out) {
    const uint64_t packed = mppm::speedrun::sCaveSeed.load();
    if ((packed >> 32) == 0 || caveFile == nullptr || floor < 0) {
        return 0;
    }
    // One stream per cave and sublevel, so a route that visits caves in another order still gets
    // the same layouts.
    *out = mppm::seed::derive(static_cast<mppm::seed::Seed>(packed), std::string("cave:") + caveFile,
        static_cast<uint32_t>(floor));
    return 1;
}

extern "C" void p2_host_card_setup(void) {
    if (!mppm::speedrun::vanilla_mode()) {
        const std::filesystem::path& images = mppm::card_image::folder();
        if (gP2Config.cardFileType == CARD_RAWIMAGE) {
            // The empty name leaves the trailing slash that marks a folder.
            CARDSetBasePath(borealis::io::fs_path_to_string(images / "").c_str(), -1);
        }
        return;
    }
    // Its own card, so a Vanilla Rules run never starts from (or overwrites) a normal save.
    const std::string dir = mppm::speedrun::vanilla_card_dir_utf8();
    std::error_code ec;
    const std::filesystem::path path = borealis::io::fs_path_from_utf8(dir);
    std::filesystem::create_directories(path, ec);
    if (ec) {
        // Still pointed there: no memory card beats a run on top of the normal saves.
        std::fprintf(stderr, "speedrun: cannot create %s: %s\n", dir.c_str(),
            ec.message().c_str());
    }
    // UTF-8, with the trailing slash that marks a folder (port/patches/aurora/0012 makes Aurora read
    // it as UTF-8, as it reads the user data path).
    CARDSetBasePath(dir.c_str(), -1);
}
