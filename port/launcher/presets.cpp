#include "presets.hpp"

#include "branding.hpp"
#include "p2_data_dir.hpp"
#include "../rando/pure/permalink.hpp"

#include <borealis/config.hpp>
#include <borealis/io.hpp>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>

namespace mppm::presets {
namespace {

namespace fs = std::filesystem;
using borealis::config::InvalidValueError;

constexpr const char* kExtension    = ".json";
constexpr const char* kPreviousFile = "_previous.json"; // file_stem never makes a leading "_"
constexpr const char* kPreviousName = "Before the last preset";
constexpr size_t kMaxEntries        = 200;

std::optional<Preset> sRace;

fs::path data_path() {
    const std::string& dir = mppm::data_dir_utf8();
    return dir.empty() ? fs::path(".") : borealis::io::fs_path_from_utf8(dir);
}

fs::path folder() { return data_path() / "presets"; }
fs::path race_path() { return data_path() / "race.json"; }

// The bytes of a file, or nullopt when it can't be read or is larger than a preset can be.
std::optional<std::string> read_location(const std::string& location) {
    auto opened = borealis::io::open(location);
    if (opened.status != borealis::io::Status::Ok || opened.file.size() > kMaxFileBytes) {
        return std::nullopt;
    }
    // Read to the end rather than size() bytes: a stream (an Android content:// provider) has no size.
    std::string bytes(kMaxFileBytes + 1, '\0');
    size_t length = 0;
    while (length < bytes.size()) {
        const auto got = static_cast<size_t>(opened.file.read(bytes.data() + length, bytes.size() - length));
        length += got;
        if (got == 0 || !opened.file.error().empty()) {
            break;
        }
    }
    if (length > kMaxFileBytes || !opened.file.error().empty()) {
        return std::nullopt;
    }
    bytes.resize(length);
    return bytes;
}

// Written beside and renamed over, so a crash mid-write never leaves half a file.
Result write(const fs::path& path, const Preset& preset) {
    const std::string text = serialize(preset);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::path temp = path;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (out.fail()) {
            fs::remove(temp, ec);
            return {"The preset couldn't be written to the data folder."};
        }
    }
    if (std::string error; !borealis::io::atomic_replace(temp, path, error)) {
        std::fprintf(stderr, "mppm: preset: %s\n", error.c_str());
        fs::remove(temp, ec);
        return {"The preset couldn't be written to the data folder."};
    }
    return {};
}

// "video.frameRate" -> "Video": the first part of the key, as the Settings tabs are named. A new
// group of settings gets a section of its own without a change here.
std::string section_title(const std::string& key) {
    if (key.starts_with("interface.speedrun")) {
        return "Speedrun";
    }
    const std::string prefix = key.substr(0, key.find('.'));
    static const std::map<std::string, std::string> kTitles = {
        {"game", "Gameplay"}, {"cheat", "Cheats"}, {"rando", "Randomizer"}};
    if (const auto it = kTitles.find(prefix); it != kTitles.end()) {
        return it->second;
    }
    std::string title = prefix;
    if (!title.empty()) {
        title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
    }
    return title;
}

// The preset's value for a setting, under its key or an older one (VarOptions::aliases).
const nlohmann::json* find_value(const nlohmann::json& settings, const Meta& m) {
    if (const auto it = settings.find(m.var->key()); it != settings.end()) {
        return &*it;
    }
    for (const std::string& alias : m.var->aliases()) {
        if (const auto it = settings.find(alias); it != settings.end()) {
            return &*it;
        }
    }
    return nullptr;
}

// The preset's race settings, normalized; defaults for the ones it doesn't have.
nlohmann::json race_values(const Preset& preset) {
    nlohmann::json out = nlohmann::json::object();
    for (const Meta& m : settings_meta()) {
        if (!settings_race_relevant(m) || !settings_shareable(m)) {
            continue;
        }
        if (const auto* value = find_value(preset.settings, m)) {
            try {
                out[m.var->key()] = m.normalize(*m.var, *value);
            } catch (const InvalidValueError&) {
                // race_problem refuses these; a hand-edited race.json gets the default.
            }
        }
    }
    return out;
}

} // namespace

// ---- Settings to presets and back ----

Preset capture(std::string_view name) {
    Preset preset;
    preset.name = clean_name(name);
    preset.app  = branding::kVersion;
    for (const Meta& m : settings_meta()) {
        if (!settings_shareable(m)) {
            continue;
        }
        nlohmann::json value = m.userJson(*m.var);
        if (value.is_string() && !valid_text(value.get_ref<const std::string&>())) {
            continue; // e.g. a seed pasted with invisible characters: the file would not read back
        }
        preset.settings[m.var->key()] = std::move(value);
    }
    return preset;
}

Review review(const Preset& preset) {
    Review out;
    for (const auto& [key, value] : preset.settings.items()) {
        const Meta* m = find_meta(std::string_view(key));
        if (m == nullptr) {
            ++out.unknown;
        } else if (!settings_shareable(*m)) {
            ++out.notShared;
        }
    }
    for (const Meta& m : settings_meta()) {
        if (!settings_shareable(m)) {
            continue;
        }
        const nlohmann::json* given = find_value(preset.settings, m);
        if (given == nullptr) {
            ++out.missing;
            continue;
        }
        nlohmann::json value;
        try {
            value = m.normalize(*m.var, *given);
        } catch (const InvalidValueError&) {
            ++out.invalid;
            out.raceBroken = out.raceBroken || settings_race_relevant(m);
            continue;
        }
        const std::string title = section_title(m.var->key());
        auto section = std::ranges::find(out.sections, title, &Section::title);
        if (section == out.sections.end()) {
            section = out.sections.insert(out.sections.end(), Section{title, {}});
        }
        if (m.var->key().starts_with("cheat.") && value != m.defaultJson(*m.var)) {
            out.cheats = true;
        }
        if (value != m.userJson(*m.var)) {
            section->changes.push_back({&m, std::move(value)});
            ++out.changes;
        }
    }
    return out;
}

int apply(const Review& review, const std::set<std::string>& skip) {
    int applied = 0;
    for (const Section& section : review.sections) {
        if (skip.contains(section.title)) {
            continue;
        }
        for (const Change& change : section.changes) {
            try {
                change.meta->var->set_json(change.value);
                ++applied;
            } catch (const InvalidValueError& e) { // review() checked it
                std::fprintf(stderr, "mppm: preset: %s: %s\n", change.meta->var->key().c_str(), e.what());
            }
        }
    }
    borealis::config::flush();
    return applied;
}

// ---- The player's presets ----

Library list() {
    Library out;
    std::error_code ec;
    size_t own = 0; // the kept settings don't take one of the player's places
    for (fs::directory_iterator it(folder(), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code fileError;
        if (it->path().extension() != kExtension || !it->is_regular_file(fileError)) {
            continue;
        }
        const bool previous = it->path().filename() == kPreviousFile;
        if (!previous && own >= kMaxEntries) {
            continue;
        }
        const auto bytes = read_location(borealis::io::fs_path_to_string(it->path()));
        auto parsed = bytes ? parse(*bytes) : ParseResult{};
        if (!parsed.preset) {
            ++out.unreadable;
            continue;
        }
        out.entries.push_back({borealis::io::fs_path_to_string(it->path().filename()), std::move(*parsed.preset)});
        own += previous ? 0 : 1;
    }
    // The kept settings last; the rest by name.
    std::ranges::sort(out.entries, [](const Entry& a, const Entry& b) {
        const bool pa = a.file == kPreviousFile, pb = b.file == kPreviousFile;
        return pa != pb ? pb : a.preset.name != b.preset.name ? a.preset.name < b.preset.name : a.file < b.file;
    });
    return out;
}

std::string folder_utf8() {
    return borealis::io::fs_path_to_string(folder());
}

std::string path_utf8(const std::string& file) {
    return borealis::io::fs_path_to_string(folder() / borealis::io::fs_path_from_utf8(file));
}

Result add(Preset preset, std::string* file) {
    const Library library = list();
    if (std::ranges::count_if(library.entries, [](const Entry& e) { return e.file != kPreviousFile; }) >=
        static_cast<std::ptrdiff_t>(kMaxEntries)) {
        return {"There are too many presets. Delete some first."};
    }
    const std::string name = clean_name(preset.name);
    preset.name = name;
    for (int n = 2; std::ranges::any_of(library.entries, [&](const Entry& e) { return e.preset.name == preset.name; }); ++n) {
        // The number has to survive the length limit: shorten the name, not the number.
        const std::string suffix = " " + std::to_string(n);
        std::string base = name;
        while (clean_name(base + suffix) != base + suffix && !base.empty()) {
            base.pop_back();
        }
        preset.name = clean_name(base + suffix);
    }
    const std::string stem = file_stem(preset.name);
    std::string id = stem + kExtension;
    std::error_code ec;
    for (int n = 2; fs::exists(folder() / id, ec); ++n) {
        id = stem + "-" + std::to_string(n) + kExtension;
    }
    Result result = write(folder() / id, preset);
    if (result && file != nullptr) {
        *file = id;
    }
    return result;
}

Result keep_previous() {
    return write(folder() / kPreviousFile, capture(kPreviousName));
}

Result remove(const std::string& file) {
    std::error_code ec;
    if (!fs::remove(folder() / borealis::io::fs_path_from_utf8(file), ec) || ec) {
        return {"The preset couldn't be deleted."};
    }
    return {};
}

Result import_from(const std::string& location, std::string* file) {
    const auto bytes = read_location(location);
    if (!bytes) {
        return {"The file couldn't be read, or it is too large to be a preset."};
    }
    auto parsed = parse(*bytes);
    if (!parsed.preset) {
        return {parsed.error};
    }
    return add(std::move(*parsed.preset), file);
}

// ---- The race ----

const Preset* race() {
    return sRace ? &*sRace : nullptr;
}

std::string race_problem(const Preset& preset) {
    if (review(preset).raceBroken) {
        return "This preset has a value this version can't use, so the game could differ from the other racers'.";
    }
    const nlohmann::json values = race_values(preset);
    const auto text = [&values](const char* key) {
        const auto it = values.find(key);
        return it != values.end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    const auto on = values.find(settings().rando.enabled.key());
    if (on != values.end() && *on == true) {
        const std::string permalink = text("rando.permalink");
        if (!permalink.empty()) {
            if (!rando::decode_permalink(permalink)) {
                return "Its randomizer permalink isn't valid.";
            }
        } else if (!rando::seed_from_text(text("rando.seed"))) {
            return "Its randomizer has no seed, so every racer would get another game. Set a Seed or a Permalink "
                   "and save the preset again.";
        }
    }
    return {};
}

void race_boot() {
    std::error_code ec;
    if (!fs::exists(race_path(), ec)) {
        return;
    }
    const auto bytes = read_location(borealis::io::fs_path_to_string(race_path()));
    auto parsed = bytes ? parse(*bytes) : ParseResult{std::nullopt, "race.json can't be read."};
    if (!parsed.preset) {
        std::fprintf(stderr, "mppm: race: off: %s\n", parsed.error.c_str());
        return;
    }
    sRace = std::move(*parsed.preset);
    lock_race_settings(race_values(*sRace));
    std::fprintf(stderr, "mppm: race: on: %s\n", sRace->name.c_str());
}

Result race_start(const Preset& preset) {
    if (std::string problem = race_problem(preset); !problem.empty()) {
        return {problem};
    }
    if (Result result = write(race_path(), preset); !result) {
        return result;
    }
    sRace = preset;
    lock_race_settings(race_values(preset));
    std::fprintf(stderr, "mppm: race: on: %s\n", preset.name.c_str());
    return {};
}

Result race_end() {
    std::error_code ec;
    fs::remove(race_path(), ec);
    if (ec) {
        return {"The race couldn't be ended: race.json in the data folder can't be deleted."};
    }
    sRace.reset();
    unlock_race_settings();
    std::fprintf(stderr, "mppm: race: off\n");
    return {};
}

std::string current_race_code(std::string_view content) {
    nlohmann::json values = nlohmann::json::object();
    for (const Meta& m : settings_meta()) {
        if (settings_race_relevant(m)) {
            values[m.var->key()] = m.var->to_json();
        }
    }
    return race_code(values, content);
}

} // namespace mppm::presets
