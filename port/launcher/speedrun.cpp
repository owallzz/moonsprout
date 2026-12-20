#include "speedrun.hpp"

#include "p2_data_dir.hpp"
#include "restart.hpp"
#include "settings.hpp"
#include "ui/ui.hpp"

#include <aurora/lib/window.hpp>
#include <borealis/io.hpp>
#include <fmt/format.h>
#include <mppm/launcher.hpp>
#include <nlohmann/json.hpp>
#include <p2_host.h>

#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace mppm::speedrun {
namespace {

namespace fs = std::filesystem;

Timer sTimer;
bool sLoaded = false;
Ms sClock = 0;          // the run clock, ms
uint64_t sLastNs = 0;   // SDL ticks at the previous update
bool sLastCounted = false;

fs::path best_path() {
    const std::string& dir = mppm::data_dir_utf8();
    return (dir.empty() ? fs::path(".") : borealis::io::fs_path_from_utf8(dir)) / "speedrun.json";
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

bool has_best() {
    if (!sLoaded) {
        sTimer.set_best(load_best());
        sLoaded = true;
    }
    return !sTimer.best().empty();
}

bool clear_best() {
    sTimer.set_best({});
    sLoaded = true;
    std::error_code ec;
    fs::remove(best_path(), ec);
    return !ec;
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
        return;
    }
    has_best(); // loads the personal best once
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
