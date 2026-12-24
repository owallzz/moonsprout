#pragma once
// A small streaming .zip reader on zlib, for installing texture packs: stored and deflate entries,
// ZIP64 (packs run to several GB), CRC-checked. No encryption, no multi-part archives.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace mppm::zip {

struct Entry {
    std::string name;            // '/'-separated path inside the archive, UTF-8
    uint64_t compressedSize = 0;
    uint64_t size           = 0; // uncompressed
    uint64_t localOffset    = 0;
    uint32_t crc            = 0;
    uint16_t method         = 0; // 0 stored, 8 deflate
    bool directory          = false;
    bool encrypted          = false;
};

// Reads the central directory. False with `error` set when the file is not a readable zip, or when it
// has more than `maxEntries` entries (0: any number), which is checked before memory is used for them.
bool list(const std::filesystem::path& archive, std::vector<Entry>& out, std::string& error, uint64_t maxEntries = 0);

// Called with the bytes of compressed data consumed so far; return false to stop (cancel).
using Progress = std::function<bool(uint64_t compressedDone)>;

// Writes one entry to `dest` (parent folders made). False with `error` set on a read, write,
// format or CRC error, or when `progress` asked to stop (error is then "canceled").
bool extract(const std::filesystem::path& archive, const Entry& entry, const std::filesystem::path& dest,
    uint64_t progressBase, const Progress& progress, std::string& error);

// A safe relative path for an entry name: no drive, no root, no "..". Empty when unsafe.
std::filesystem::path safe_relative_path(const std::string& name);

} // namespace mppm::zip
