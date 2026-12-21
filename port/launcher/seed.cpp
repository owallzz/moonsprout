#include "seed.hpp"

#include <cstdio>

namespace mppm::seed {
namespace {

std::string_view trim(std::string_view s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

std::optional<Seed> parse_hex(std::string_view s) {
    if (s.empty() || s.size() > 8) {
        return std::nullopt;
    }
    Seed v = 0;
    for (const char c : s) {
        const int d = hex_digit(c);
        if (d < 0) {
            return std::nullopt;
        }
        v = v << 4 | static_cast<Seed>(d);
    }
    return v;
}

std::optional<Seed> parse_decimal(std::string_view s) {
    if (s.empty() || s.size() > 10) {
        return std::nullopt;
    }
    uint64_t v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        v = v * 10 + static_cast<uint64_t>(c - '0');
    }
    if (v > 0xFFFFFFFFull) {
        return std::nullopt;
    }
    return static_cast<Seed>(v);
}

} // namespace

uint32_t mix(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

uint32_t hash(std::string_view text) {
    uint32_t h = 2166136261u;
    for (const unsigned char c : text) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

std::optional<Seed> parse(std::string_view text) {
    const std::string_view s = trim(text);
    if (s.empty()) {
        return std::nullopt;
    }
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (auto v = parse_hex(s.substr(2))) {
            return v;
        }
    } else if (auto v = parse_decimal(s)) {
        return v;
    } else if (s.size() == 8) {
        if (auto v = parse_hex(s)) {
            return v;
        }
    }
    return hash(s);
}

std::string format(Seed seed) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%08X", static_cast<unsigned>(seed));
    return buf;
}

Seed derive(Seed seed, std::string_view label, uint32_t index) {
    return mix(mix(seed ^ hash(label)) + index * 0x9E3779B9u);
}

} // namespace mppm::seed
