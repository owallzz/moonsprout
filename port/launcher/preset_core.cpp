#include "preset_core.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>

namespace mppm::presets {
namespace {

constexpr const char* kFormat = "moonsprout-preset";

// Decodes one code point at text[i] and moves i past it. Returns false on a malformed sequence and
// moves i past one byte.
bool next_code_point(std::string_view text, size_t& i, uint32_t& cp) {
    const auto byte = [&](size_t at) { return static_cast<unsigned char>(text[at]); };
    const unsigned char lead = byte(i);
    size_t length = 0;
    uint32_t min  = 0;
    if (lead < 0x80) {
        cp = lead;
        ++i;
        return true;
    }
    if ((lead & 0xE0) == 0xC0) {
        length = 2, min = 0x80, cp = lead & 0x1F;
    } else if ((lead & 0xF0) == 0xE0) {
        length = 3, min = 0x800, cp = lead & 0x0F;
    } else if ((lead & 0xF8) == 0xF0) {
        length = 4, min = 0x10000, cp = lead & 0x07;
    }
    if (length == 0 || i + length > text.size()) {
        ++i;
        return false;
    }
    for (size_t k = 1; k < length; ++k) {
        if ((byte(i + k) & 0xC0) != 0x80) {
            ++i;
            return false;
        }
        cp = cp << 6 | (byte(i + k) & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        ++i;
        return false;
    }
    i += length;
    return true;
}

// Control characters, line separators, and the marks that reorder the text around them.
bool unsafe(uint32_t cp) {
    return cp < 0x20 || (cp >= 0x7F && cp < 0xA0) || cp == 0x061C || cp == 0x200E || cp == 0x200F ||
           (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069) || cp == 0xFEFF;
}

// `text` without malformed and unsafe characters, at most maxChars code points, trimmed.
std::string clean(std::string_view text, size_t maxChars) {
    std::string out;
    size_t chars = 0;
    for (size_t i = 0; i < text.size() && chars < maxChars;) {
        const size_t start = i;
        uint32_t cp = 0;
        if (!next_code_point(text, i, cp) || unsafe(cp) || (out.empty() && cp == ' ')) {
            continue;
        }
        out.append(text.substr(start, i - start));
        ++chars;
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}

ParseResult fail(std::string error) {
    return {std::nullopt, std::move(error)};
}

uint32_t fnv1a(uint32_t h, std::string_view text) {
    for (const char c : text) {
        h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
    }
    return h;
}

} // namespace

ParseResult parse(std::string_view bytes) {
    constexpr const char* kNotPreset = "This file isn't a Moonsprout preset.";
    constexpr const char* kDamaged   = "This preset is damaged.";
    if (bytes.empty() || bytes.size() > kMaxFileBytes) {
        return fail(kNotPreset);
    }
    const auto root = nlohmann::json::parse(bytes, nullptr, /*allow_exceptions=*/false);
    if (!root.is_object()) {
        return fail(kNotPreset);
    }
    const auto format = root.find("format");
    if (format == root.end() || !format->is_string() || format->get_ref<const std::string&>() != kFormat) {
        return fail(kNotPreset);
    }
    const auto version = root.find("version");
    if (version == root.end() || !version->is_number_integer()) {
        return fail(kDamaged);
    }
    if (version->get<int64_t>() > kFormatVersion) {
        return fail("This preset was made by a newer version of Moonsprout. Update to use it.");
    }
    if (version->get<int64_t>() < 1) {
        return fail(kDamaged);
    }
    const auto settings = root.find("settings");
    if (settings == root.end() || !settings->is_object() || settings->size() > kMaxSettings) {
        return fail(kDamaged);
    }
    for (const auto& [key, value] : settings->items()) {
        const bool scalar = value.is_boolean() || value.is_number() || value.is_string();
        if (!scalar || key.empty() || key.size() > kMaxKeyBytes) {
            return fail(kDamaged);
        }
        // Seeds and choices: a longer one, or one with characters that don't show, is not real.
        if (value.is_string() && !valid_text(value.get_ref<const std::string&>())) {
            return fail(kDamaged);
        }
    }
    Preset preset;
    const auto text = [&root](const char* key) {
        const auto it = root.find(key);
        return it != root.end() && it->is_string() ? it->get<std::string>() : std::string{};
    };
    preset.name     = clean_name(text("name"));
    preset.app      = clean(text("app"), 32);
    preset.settings = *settings;
    return {std::move(preset), {}};
}

std::string serialize(const Preset& preset) {
    nlohmann::ordered_json root;
    root["format"]  = kFormat;
    root["version"] = kFormatVersion;
    root["name"]    = clean_name(preset.name);
    root["app"]     = preset.app;
    root["settings"] = preset.settings;
    return root.dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n";
}

bool valid_text(std::string_view text) {
    if (text.size() > kMaxTextBytes) {
        return false;
    }
    for (size_t i = 0; i < text.size();) {
        uint32_t cp = 0;
        if (!next_code_point(text, i, cp) || unsafe(cp)) {
            return false;
        }
    }
    return true;
}

std::string clean_name(std::string_view name) {
    std::string out = clean(name, kMaxNameChars);
    return out.empty() ? "Preset" : out;
}

std::string file_stem(std::string_view name) {
    std::string out;
    for (const char c : name) {
        const bool upper = c >= 'A' && c <= 'Z';
        if (upper || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out.push_back(upper ? static_cast<char>(c - 'A' + 'a') : c);
        } else if (!out.empty() && out.back() != '-') {
            out.push_back('-');
        }
    }
    while (!out.empty() && out.back() == '-') {
        out.pop_back();
    }
    const bool device = out == "con" || out == "prn" || out == "aux" || out == "nul" ||
                        (out.size() == 4 && (out.starts_with("com") || out.starts_with("lpt")) && out[3] >= '0' && out[3] <= '9');
    if (out.empty() || device) {
        return out.empty() ? "preset" : "preset-" + out;
    }
    return out;
}

std::string race_code(const nlohmann::json& settings, std::string_view content) {
    uint32_t h = 2166136261u;
    // nlohmann::json objects iterate in key order, so the code does not depend on the file's order.
    for (const auto& [key, value] : settings.items()) {
        h = fnv1a(h, key + "=" + value.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n");
    }
    h = fnv1a(h, content);
    char text[16];
    std::snprintf(text, sizeof text, "%04X-%04X", h >> 16, h & 0xFFFF);
    return text;
}

} // namespace mppm::presets
