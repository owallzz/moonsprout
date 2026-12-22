#include "zip_extract.hpp"

#include <borealis/io.hpp>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>

namespace mppm::zip {
namespace {

constexpr uint32_t kEocdSig        = 0x06054b50;
constexpr uint32_t kZip64LocSig    = 0x07064b50;
constexpr uint32_t kZip64EocdSig   = 0x06064b50;
constexpr uint32_t kCentralSig     = 0x02014b50;
constexpr uint32_t kLocalSig       = 0x04034b50;
constexpr size_t kChunk            = 1 << 18;

uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) { return rd16(p) | (static_cast<uint32_t>(rd16(p + 2)) << 16); }
uint64_t rd64(const uint8_t* p) { return rd32(p) | (static_cast<uint64_t>(rd32(p + 4)) << 32); }

bool read_at(std::ifstream& f, uint64_t offset, void* buf, size_t len) {
    f.clear();
    f.seekg(static_cast<std::streamoff>(offset));
    f.read(static_cast<char*>(buf), static_cast<std::streamsize>(len));
    return static_cast<size_t>(f.gcount()) == len;
}

} // namespace

std::filesystem::path safe_relative_path(const std::string& name) {
    std::filesystem::path out;
    size_t start = 0;
    while (start <= name.size()) {
        size_t end = name.find_first_of("/\\", start);
        if (end == std::string::npos) {
            end = name.size();
        }
        const std::string part = name.substr(start, end - start);
        if (part == "..") {
            return {};
        }
        if (!part.empty() && part != ".") {
            if (part.find(':') != std::string::npos) {
                return {}; // drive letters and alternate data streams
            }
            out /= borealis::io::fs_path_from_utf8(part);
        }
        start = end + 1;
    }
    return out;
}

bool list(const std::filesystem::path& archive, std::vector<Entry>& out, std::string& error, uint64_t maxEntries) {
    out.clear();
    std::ifstream f(archive, std::ios::binary);
    if (!f) {
        error = "could not open the downloaded file";
        return false;
    }
    f.seekg(0, std::ios::end);
    const uint64_t fileSize = static_cast<uint64_t>(f.tellg());
    if (fileSize < 22) {
        error = "the downloaded file is not a zip archive";
        return false;
    }

    // End of central directory: in the last 64 KiB + 22 bytes (comment up to 65535 bytes).
    const uint64_t tailLen = std::min<uint64_t>(fileSize, 65535 + 22);
    std::vector<uint8_t> tail(static_cast<size_t>(tailLen));
    if (!read_at(f, fileSize - tailLen, tail.data(), tail.size())) {
        error = "could not read the downloaded file";
        return false;
    }
    int64_t eocd = -1;
    for (int64_t i = static_cast<int64_t>(tail.size()) - 22; i >= 0; --i) {
        if (rd32(&tail[static_cast<size_t>(i)]) == kEocdSig) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) {
        error = "the downloaded file is not a complete zip archive";
        return false;
    }
    const uint8_t* e  = &tail[static_cast<size_t>(eocd)];
    uint64_t count    = rd16(e + 10);
    uint64_t cdSize   = rd32(e + 12);
    uint64_t cdOffset = rd32(e + 16);

    const uint64_t eocdAbs = fileSize - tailLen + static_cast<uint64_t>(eocd);
    if (eocdAbs >= 20) {
        uint8_t loc[20];
        if (read_at(f, eocdAbs - 20, loc, sizeof(loc)) && rd32(loc) == kZip64LocSig) {
            uint8_t z[56];
            if (!read_at(f, rd64(loc + 8), z, sizeof(z)) || rd32(z) != kZip64EocdSig) {
                error = "the zip64 directory is damaged";
                return false;
            }
            count    = rd64(z + 32);
            cdSize   = rd64(z + 40);
            cdOffset = rd64(z + 48);
        }
    }
    if (cdOffset > fileSize || cdSize > fileSize - cdOffset || cdSize > (uint64_t{1} << 31)) {
        error = "the zip directory is damaged";
        return false;
    }

    if (maxEntries != 0 && (count > maxEntries || cdSize > maxEntries * 1024)) {
        error = "it has too many files";
        return false;
    }

    std::vector<uint8_t> cd(static_cast<size_t>(cdSize));
    if (!read_at(f, cdOffset, cd.data(), cd.size())) {
        error = "could not read the zip directory";
        return false;
    }
    size_t p = 0;
    out.reserve(static_cast<size_t>(std::min<uint64_t>(count, 1u << 20)));
    for (uint64_t n = 0; n < count; ++n) {
        if (p + 46 > cd.size() || rd32(&cd[p]) != kCentralSig) {
            error = "the zip directory is damaged";
            return false;
        }
        const uint8_t* c       = &cd[p];
        const uint16_t flags   = rd16(c + 8);
        const uint16_t nameLen = rd16(c + 28);
        const uint16_t extraLen = rd16(c + 30);
        const uint16_t commentLen = rd16(c + 32);
        if (p + 46 + nameLen + extraLen + commentLen > cd.size()) {
            error = "the zip directory is damaged";
            return false;
        }
        Entry entry;
        entry.method         = rd16(c + 10);
        entry.crc            = rd32(c + 16);
        entry.compressedSize = rd32(c + 20);
        entry.size           = rd32(c + 24);
        entry.localOffset    = rd32(c + 42);
        entry.encrypted      = (flags & 1) != 0;
        entry.name.assign(reinterpret_cast<const char*>(c + 46), nameLen);
        entry.directory = !entry.name.empty() && (entry.name.back() == '/' || entry.name.back() == '\\');

        // ZIP64 extra field: the 0xFFFFFFFF fields, in this order.
        const uint8_t* x    = c + 46 + nameLen;
        const uint8_t* xEnd = x + extraLen;
        while (x + 4 <= xEnd) {
            const uint16_t id  = rd16(x);
            const uint16_t len = rd16(x + 2);
            const uint8_t* d   = x + 4;
            if (d + len > xEnd) {
                break;
            }
            if (id == 0x0001) {
                const uint8_t* q = d;
                if (entry.size == 0xFFFFFFFFu && q + 8 <= d + len) {
                    entry.size = rd64(q);
                    q += 8;
                }
                if (entry.compressedSize == 0xFFFFFFFFu && q + 8 <= d + len) {
                    entry.compressedSize = rd64(q);
                    q += 8;
                }
                if (entry.localOffset == 0xFFFFFFFFu && q + 8 <= d + len) {
                    entry.localOffset = rd64(q);
                }
            }
            x = d + len;
        }
        out.push_back(std::move(entry));
        p += 46 + nameLen + extraLen + commentLen;
    }
    return true;
}

bool extract(const std::filesystem::path& archive, const Entry& entry, const std::filesystem::path& dest,
    uint64_t progressBase, const Progress& progress, std::string& error) {
    if (entry.encrypted) {
        error = "the archive is encrypted";
        return false;
    }
    if (entry.method != 0 && entry.method != 8) {
        error = "the archive uses an unsupported compression method";
        return false;
    }
    std::ifstream f(archive, std::ios::binary);
    uint8_t lh[30];
    if (!f || !read_at(f, entry.localOffset, lh, sizeof(lh)) || rd32(lh) != kLocalSig) {
        error = "the archive is damaged";
        return false;
    }
    uint64_t pos = entry.localOffset + 30 + rd16(lh + 26) + rd16(lh + 28);

    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    std::ofstream o(dest, std::ios::binary | std::ios::trunc);
    if (!o) {
        error = "could not write " + borealis::io::fs_path_to_string(dest);
        return false;
    }

    std::vector<uint8_t> in(kChunk);
    std::vector<uint8_t> outBuf(kChunk);
    z_stream zs{};
    if (entry.method == 8 && inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        error = "zlib init failed";
        return false;
    }
    std::unique_ptr<z_stream, int (*)(z_stream*)> guard(entry.method == 8 ? &zs : nullptr, inflateEnd);

    uLong crc          = crc32(0, nullptr, 0);
    uint64_t remaining = entry.compressedSize;
    uint64_t written   = 0;
    // The directory's size was checked against the limits: never write more than it promised.
    const auto too_long = [&](size_t next) {
        if (next <= entry.size - written) {
            return false;
        }
        error = "the archive is damaged (" + entry.name + " is longer than it says)";
        return true;
    };
    f.clear();
    f.seekg(static_cast<std::streamoff>(pos));
    bool streamEnd = false;
    while (remaining > 0 && !streamEnd) {
        const size_t want = static_cast<size_t>(std::min<uint64_t>(remaining, in.size()));
        f.read(reinterpret_cast<char*>(in.data()), static_cast<std::streamsize>(want));
        if (static_cast<size_t>(f.gcount()) != want) {
            error = "the archive is truncated";
            return false;
        }
        remaining -= want;
        if (entry.method == 0) {
            if (too_long(want)) {
                return false;
            }
            crc = crc32(crc, in.data(), static_cast<uInt>(want));
            o.write(reinterpret_cast<const char*>(in.data()), static_cast<std::streamsize>(want));
            written += want;
        } else {
            zs.next_in  = in.data();
            zs.avail_in = static_cast<uInt>(want);
            while (zs.avail_in > 0 || (remaining == 0 && !streamEnd)) {
                zs.next_out  = outBuf.data();
                zs.avail_out = static_cast<uInt>(outBuf.size());
                const int r  = inflate(&zs, Z_NO_FLUSH);
                if (r != Z_OK && r != Z_STREAM_END && r != Z_BUF_ERROR) {
                    error = "the archive is damaged (inflate failed)";
                    return false;
                }
                const size_t got = outBuf.size() - zs.avail_out;
                if (too_long(got)) {
                    return false;
                }
                crc              = crc32(crc, outBuf.data(), static_cast<uInt>(got));
                o.write(reinterpret_cast<const char*>(outBuf.data()), static_cast<std::streamsize>(got));
                written += got;
                if (r == Z_STREAM_END) {
                    streamEnd = true;
                    break;
                }
                if (got == 0 && (r == Z_BUF_ERROR || zs.avail_in == 0)) {
                    break;
                }
            }
        }
        if (!o) {
            error = "could not write " + borealis::io::fs_path_to_string(dest) + " (disk full?)";
            return false;
        }
        if (progress && !progress(progressBase + (entry.compressedSize - remaining))) {
            error = "canceled";
            return false;
        }
    }
    o.close();
    if (!o) {
        error = "could not write " + borealis::io::fs_path_to_string(dest) + " (disk full?)";
        return false;
    }
    if (written != entry.size || static_cast<uint32_t>(crc) != entry.crc) {
        error = "the archive is damaged (" + entry.name + " fails its checksum)";
        return false;
    }
    return true;
}

} // namespace mppm::zip
