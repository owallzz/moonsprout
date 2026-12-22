// Presets and the race lockout (docs/launcher/PRESETS.md): the file format against bad input
// (preset_core.hpp), and what presets carry, change and lock with the real settings table
// (settings.cpp, presets.cpp) in a scratch data folder.
// `cmake --build build-pc --target preset_test`, then run it (or `ctest -L unit`). Exit 0 on pass.
#include "launcher/presets.hpp"

#include <borealis/config.hpp>
#include <borealis/io.hpp>
#include <nlohmann/json.hpp>
#include <p2_config.h>
#include <p2_host.h>

#include <SDL3/SDL_stdinc.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace mppm;
namespace fs = std::filesystem;
using nlohmann::json;

// What settings.cpp hands the game (bind_game_config, never called here).
extern "C" {
P2Config gP2Config;
void p2_audio_set_master_gain(float) {}
void p2_audio_set_debug(int, int) {}
void p2_audio_set_effects(int) {}
void p2_audio_set_dump_path(const char*) {}
void p2_sched_set_debug(int) {}
}

static int sFailures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);          \
            ++sFailures;                                                                           \
        }                                                                                          \
    } while (0)

static fs::path sDir;

static std::string file_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

static void reset_all() {
    for (const Meta& m : settings_meta()) {
        m.var->reset();
    }
}

static presets::Preset make(json values) {
    presets::Preset p;
    p.name     = "Test";
    p.settings = std::move(values);
    return p;
}

static std::string wrap(const std::string& settings, const std::string& version = "1") {
    return R"({"format":"moonsprout-preset","version":)" + version + R"(,"name":"x","settings":)" + settings + "}";
}

static void test_parse_rejects() {
    const auto bad = [](const std::string& text) { return !presets::parse(text).preset && !presets::parse(text).error.empty(); };
    CHECK(bad(""));
    CHECK(bad("not json"));
    CHECK(bad("[]"));
    CHECK(bad("{}"));
    CHECK(bad(R"({"video.vsync":false})")); // a config.json is not a preset
    CHECK(bad(R"({"format":"other","version":1,"settings":{}})"));
    CHECK(bad(wrap("{}", "2")));
    CHECK(bad(wrap("{}", "0")));
    CHECK(bad(wrap("{}", "\"1\"")));
    CHECK(bad(wrap("{}", "18446744073709551615")));
    CHECK(bad(wrap("[]")));
    CHECK(bad(wrap(R"({"a":{"b":1}})")));
    CHECK(bad(wrap(R"({"a":[1]})")));
    CHECK(bad(wrap(R"({"a":null})")));
    CHECK(bad(wrap(R"({"a":1e999})")));
    CHECK(bad(wrap(R"({"":1})")));
    CHECK(bad(wrap("{\"" + std::string(65, 'k') + "\":1}")));
    CHECK(bad(wrap("{\"a\":\"" + std::string(513, 'v') + "\"}")));
    CHECK(bad(wrap("{\"a\":\"\\u202Eabc\"}")));
    CHECK(bad(wrap("{\"a\":\"\\u0007\"}")));
    CHECK(bad(wrap("{\"a\":\"\xC3\x28\"}"))); // malformed UTF-8
    CHECK(bad(wrap("{}") + std::string(presets::kMaxFileBytes, ' ')));
    CHECK(bad(std::string(60000, '['))); // deep nesting neither parses nor overflows the stack
    std::string many = "{";
    for (int i = 0; i < 513; ++i) {
        many += (i ? ",\"k" : "\"k") + std::to_string(i) + "\":1";
    }
    CHECK(bad(wrap(many + "}")));
    CHECK(presets::parse(wrap("{}")).preset.has_value());
}

static void test_names() {
    CHECK(presets::clean_name("  Any% race \n") == "Any% race");
    CHECK(presets::clean_name("") == "Preset");
    CHECK(presets::clean_name("\xE2\x80\xAE" "evil") == "evil");
    CHECK(presets::clean_name("a\xFF" "b") == "ab");
    CHECK(presets::clean_name(std::string(100, 'a')).size() == presets::kMaxNameChars);
    std::string accents;
    for (int i = 0; i < 50; ++i) {
        accents += "\xC3\xA9";
    }
    CHECK(presets::clean_name(accents).size() == 2 * presets::kMaxNameChars);
    CHECK(presets::file_stem("../../Evil: Name?") == "evil-name");
    CHECK(presets::file_stem("CON") == "preset-con");
    CHECK(presets::file_stem("com1") == "preset-com1");
    CHECK(presets::file_stem("\xE3\x83\x94") == "preset");
}

static void test_nothing_private_is_shared() {
    reset_all();
    auto& s = settings();
    // Every text setting gets a marker; only the listed ones may reach the file.
    for (const Meta& m : settings_meta()) {
        if (auto* text = m.var->as<std::string>()) {
            text->set("SECRET " + m.var->key());
        }
    }
    s.video.frameRate.set("144");
    s.interface.speedrunSeed.set("moon");
    s.rando.seed.set("sprout");
    s.rando.permalink.set("");
    s.video.windowWidth.set(1234);
    const presets::Preset p = presets::capture("Mine");
    const std::string text = presets::serialize(p);
    CHECK(text.find("SECRET") == std::string::npos);
    for (const auto& [key, value] : p.settings.items()) {
        CHECK(!key.starts_with("backend.") && !key.starts_with("online.") && !key.starts_with("tools."));
    }
    CHECK(!p.settings.contains("video.windowWidth"));
    CHECK(!p.settings.contains("interface.speedrunLiveSplit"));
    CHECK(!p.settings.contains("interface.speedrunLiveSplitAddress"));
    CHECK(!p.settings.contains("audio.outputDevice"));
    CHECK(p.settings.at("video.frameRate") == "144");
    CHECK(p.settings.at("interface.speedrunSeed") == "moon");
    CHECK(p.settings.contains("cheat.pikminLimit")); // defaults are in the file too
}

static void test_round_trip() {
    reset_all();
    auto& s = settings();
    s.video.aspectRatio.set(AspectRatio::Ratio21x9);
    s.audio.musicVolume.set(35);
    s.cheat.pikminLimit.set(150);
    // An override of this run is not the player's setting.
    cvar_overlay().set(s.audio.effectsVolume, 5);
    const auto parsed = presets::parse(presets::serialize(presets::capture("Trip")));
    cvar_overlay().clear();
    CHECK(parsed.preset && parsed.preset->name == "Trip");
    CHECK(parsed.preset->settings.at("audio.effectsVolume") == 100);
    CHECK(presets::review(*parsed.preset).changes == 0);

    reset_all();
    s.input.rumble.set(false); // the preset has the default: it goes back on
    const auto review = presets::review(*parsed.preset);
    CHECK(review.changes == 4 && review.cheats && review.unknown == 0 && review.invalid == 0 && review.missing == 0);
    CHECK(presets::apply(review, {"Cheats"}) == 3); // cheats left out
    CHECK(s.video.aspectRatio.get() == AspectRatio::Ratio21x9 && s.audio.musicVolume.get() == 35);
    CHECK(s.input.rumble.get() && s.cheat.pikminLimit.get() == 100);
}

static void test_untrusted_values() {
    reset_all();
    auto& s = settings();
    const auto review = presets::review(make({
        {"backend.discPath", "C:/evil.iso"},
        {"online.serverUrl", "https://evil.example"},
        {"online.server_url", "https://evil.example"}, // its old spelling too
        {"interface.speedrunLiveSplitAddress", "evil.example:1"},
        {"tools.audioDumpPath", "C:/x"},
        {"no.suchSetting", true},
        {"audio.musicVolume", 100000},
        {"video.vsync", "maybe"},
        {"video.aspectRatio", "round"},
        {"cheat.daySpeed", -5},
        {"video.gameplay60", false}, // an older name of video.smoothMotion
    }));
    CHECK(review.notShared == 5 && review.unknown == 1 && review.invalid == 2 && !review.raceBroken);
    presets::apply(review, {});
    CHECK(s.backend.discPath.get().empty() && !s.online.serverUrl.has_user_value());
    CHECK(s.interface.speedrunLiveSplitAddress.get() == "localhost:16834");
    CHECK(s.audio.musicVolume.get() == 100 && s.cheat.daySpeed.get() == 0);
    CHECK(s.video.vsync.get() && s.video.aspectRatio.get() == AspectRatio::Auto && !s.video.smoothMotion.get());
}

static void test_library() {
    reset_all();
    std::string a, b, c;
    CHECK(presets::add(presets::capture("Race: 1"), &a) && a == "race-1.json");
    CHECK(presets::add(presets::capture("Race: 1"), &b) && b == "race-1-2.json");
    const std::string longName(presets::kMaxNameChars, 'n');
    CHECK(presets::add(presets::capture(longName)) && presets::add(presets::capture(longName), &c));
    settings().audio.musicVolume.set(1);
    CHECK(presets::keep_previous());
    std::ofstream(sDir / "presets" / "broken.json") << "{";
    const auto library = presets::list();
    CHECK(library.entries.size() == 5 && library.unreadable == 1);
    CHECK(library.entries.back().preset.name == "Before the last preset");
    int shortened = 0;
    for (const auto& e : library.entries) {
        shortened += e.preset.name == std::string(presets::kMaxNameChars - 2, 'n') + " 2";
    }
    CHECK(shortened == 1);
    const fs::path shared = sDir / "shared.json";
    fs::copy_file(sDir / "presets" / a, shared);
    std::string imported;
    CHECK(presets::import_from(borealis::io::fs_path_to_string(shared), &imported) && imported == "race-1-3.json");
    std::ofstream(shared, std::ios::trunc) << std::string(70000, ' ');
    CHECK(!presets::import_from(borealis::io::fs_path_to_string(shared)));
    CHECK(!presets::import_from(borealis::io::fs_path_to_string(sDir / "none.json")));
    CHECK(presets::remove(a) && !presets::remove(a));
}

// The kept settings have a place of their own beside the 200 presets.
static void test_library_full() {
    reset_all();
    CHECK(presets::keep_previous());
    std::string first;
    CHECK(presets::add(presets::capture("Many"), &first));
    for (int n = 1; n < 200; ++n) { // copied: adding them one by one reads the folder every time
        fs::copy_file(sDir / "presets" / first, sDir / "presets" / ("copy-" + std::to_string(n) + ".json"));
    }
    CHECK(!presets::add(presets::capture("One more")));
    const auto entries = presets::list().entries;
    CHECK(entries.size() == 201 && entries.back().file == "_previous.json");
    CHECK(presets::keep_previous());
    fs::remove_all(sDir / "presets");
}

static void test_race() {
    reset_all();
    auto& s = settings();
    s.cheat.pikminLimit.set(150);
    s.interface.speedrunSeed.set("moon");
    s.audio.musicVolume.set(70);
    const presets::Preset organiser = presets::capture("Race");

    reset_all();
    s.cheat.infiniteSprays.set(true); // a racer's own cheat
    s.audio.musicVolume.set(20);
    CHECK(presets::race_start(organiser));
    CHECK(presets::race() != nullptr && fs::exists(sDir / "race.json"));
    CHECK(s.cheat.pikminLimit.get() == 150 && s.interface.speedrunSeed.get() == "moon" && !s.cheat.infiniteSprays.get());
    CHECK(s.cheat.pikminLimit.locked() && s.rando.enabled.locked() && s.interface.speedrunVanilla.locked());
    CHECK(s.audio.musicVolume.get() == 20 && !s.audio.musicVolume.locked() && !s.video.smoothMotion.locked());
    // Neither a choice in Settings, the command line nor the environment gets past the lock.
    s.cheat.pikminLimit.set(200);
    cvar_overlay().set(s.cheat.pikminLimit, 190);
    env_overlay().set(s.cheat.pikminLimit, 180);
    CHECK(s.cheat.pikminLimit.get() == 150);
    // Every gameplay setting is covered, also ones added later.
    for (const Meta& m : settings_meta()) {
        CHECK(m.net != Net::Synced || m.var->locked());
    }
    const std::string code = presets::current_race_code("content");
    CHECK(code.size() == 9 && code[4] == '-');
    CHECK(code != presets::current_race_code("other mods"));
    // A restart: the lock comes back from race.json, with the same code.
    unlock_race_settings();
    CHECK(s.cheat.pikminLimit.get() != 150);
    presets::race_boot();
    CHECK(s.cheat.pikminLimit.get() == 150 && presets::current_race_code("content") == code);
    // Vanilla Rules sits above the race, netplay above both.
    lock_speedrun_mode();
    CHECK(s.cheat.pikminLimit.get() == 100 && presets::current_race_code("content") != code);
    speedrun_overlay().clear();
    cvar_overlay().clear();
    env_overlay().clear();
    CHECK(presets::race_end() && presets::race() == nullptr && !fs::exists(sDir / "race.json"));
    CHECK(s.cheat.pikminLimit.get() == 200 && s.cheat.infiniteSprays.get() && !s.cheat.pikminLimit.locked());
}

static void test_race_problems() {
    reset_all();
    CHECK(presets::race_problem(make({{"cheat.pikminLimit", "lots"}})) != "");
    CHECK(presets::race_problem(make({{"video.vsync", "maybe"}})).empty()); // not a race setting
    CHECK(presets::race_problem(make({{"rando.enabled", true}})) != "");    // no seed: a different game each
    CHECK(presets::race_problem(make({{"rando.enabled", true}, {"rando.seed", "  "}})) != "");
    CHECK(presets::race_problem(make({{"rando.enabled", true}, {"rando.seed", "moon"}})).empty());
    CHECK(presets::race_problem(make({{"rando.enabled", true}, {"rando.permalink", "MSR1-nope"}})) != "");
    CHECK(!presets::race_start(make({{"rando.enabled", true}})) && presets::race() == nullptr);
    std::ofstream(sDir / "race.json") << "damaged";
    presets::race_boot();
    CHECK(presets::race() == nullptr);
    fs::remove(sDir / "race.json");
}

int main() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    sDir = fs::temp_directory_path() / ("mppm-preset-test-" + std::to_string(stamp));
    fs::create_directories(sDir);
    // Before anything asks for the data folder (p2_data_dir.hpp), so the player's own is never touched.
    SDL_setenv_unsafe("RECOMPLAUNCHER_DATA", borealis::io::fs_path_to_string(sDir).c_str(), 1);
    settings();
    test_parse_rejects();
    test_names();
    test_nothing_private_is_shared();
    test_round_trip();
    test_untrusted_values();
    test_library();
    test_library_full();
    test_race();
    test_race_problems();
    std::error_code ec;
    fs::remove_all(sDir, ec);
    std::printf("preset_test: %s\n", sFailures == 0 ? "ok" : "FAILED");
    return sFailures == 0 ? 0 : 1;
}
