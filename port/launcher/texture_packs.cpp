#include "texture_packs.hpp"

#include "disc.hpp"
#include "p2_data_dir.hpp"
#include "settings.hpp"

#include <dolphin/gx/GXStruct.h>
#include <aurora/texture.hpp>
#include <borealis/config.hpp>
#include <borealis/io.hpp>

#include <cstdio>
#include <system_error>

namespace mppm::texture_packs {
namespace {

// The only disc the decomp runs; used when the header can't be read for some reason.
constexpr const char* kDefaultGameId = "GPVE01";

std::string sGameId; // empty until the disc is open
aurora::texture::ReplacementGroup sGroup;
bool sLoaded = false;
borealis::config::Connection sConnection;
bool sHooked = false;

// A folder with at least one entry. A missing or empty folder is not handed to Aurora: its loader
// would create the folder and log a "Loaded 0" line on every boot of a player without a pack.
bool has_entries(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        return false;
    }
    std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec);
    return !ec && it != std::filesystem::directory_iterator();
}

void unload() {
    if (sLoaded) {
        aurora::texture::unregister_replacements(sGroup);
        sGroup = {};
        sLoaded = false;
    }
}

void apply(bool enabled) {
    if (sGameId.empty()) {
        return; // no disc yet: on_disc_opened applies the setting
    }
    if (!enabled) {
        unload();
        return;
    }
    if (sLoaded) {
        return;
    }
    const auto dir = pack_dir(sGameId);
    if (!has_entries(dir)) {
        return;
    }
    sGroup  = aurora::texture::load_replacement_directory(dir);
    sLoaded = true;
    std::fprintf(stderr, "mppm: texture pack: %zu textures from '%s'\n", sGroup.registrations.size(),
        borealis::io::fs_path_to_string(dir).c_str());
}

} // namespace

std::filesystem::path pack_dir(const std::string& gameId) {
    const std::string& data = mppm::data_dir_utf8();
    const auto root = data.empty() ? std::filesystem::path(".") : borealis::io::fs_path_from_utf8(data);
    return root / "textures" / borealis::io::fs_path_from_utf8(gameId);
}

void suspend() {
    unload();
}

void resume() {
    apply(settings().video.texturePacks.get());
}

void on_disc_opened(const std::string& discPath) {
    std::string id = disc::inspect(discPath).gameId;
    sGameId        = id.size() == 6 ? id : std::string(kDefaultGameId);
    if (settings().tools.dumpTextures.get()) {
        // Aurora writes dumps into this folder but only makes it while loading a pack.
        std::error_code ec;
        std::filesystem::create_directories(pack_dir(sGameId).parent_path().parent_path() / "texture_dumps", ec);
    }
    auto& var      = settings().video.texturePacks;
    if (!sHooked) {
        sHooked     = true;
        sConnection = var.on_change([](bool v) { apply(v); });
    }
    apply(var.get());
}

} // namespace mppm::texture_packs
