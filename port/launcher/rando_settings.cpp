// The Randomizer settings for port/rando/rando.cpp (docs/RANDOMIZER.md).
#include "presets.hpp"
#include "settings.hpp"

#include <mppm/launcher.hpp>

#include <borealis/config.hpp>

namespace mppm::launcher {

RandoSettings rando_settings() {
    const auto& r = settings().rando;
    RandoSettings out;
    out.enabled = r.enabled.get();
    out.seed = r.seed.get();
    out.treasures = r.treasures.get();
    out.layouts = r.layouts.get();
    out.onions = r.onions.get();
    out.permalink = r.permalink.get();
    out.race = presets::race() != nullptr;
    return out;
}

void rando_store_seed(const std::string& seed) {
    auto& var = settings().rando.seed;
    var.set(seed);
    // The game took this seed at startup: it is not a change that waits for a restart.
    settings_rebase_boot_snapshot(var);
    borealis::config::flush();
}

} // namespace mppm::launcher
