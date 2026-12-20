// Self-test of port/launcher/zip_extract (texture pack installs): `ninja -C build-pc zip_extract_test`,
// then run it. Builds small archives with zlib (stored, deflated, ZIP64 records, an unsafe path, a
// corrupted entry) and checks list/extract/safe_relative_path. Exit code 0 = all passed.
#include "launcher/zip_extract.hpp"

#include <zlib.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int sFailures = 0;
#define CHECK(cond)                                                                                     \
    do {                                                                                                \
        if (!(cond)) {                                                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            ++sFailures;                                                                                \
        }                                                                                               \
    } while (0)

void put16(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(v & 0xff);
    b.push_back((v >> 8) & 0xff);
}
void put32(std::vector<uint8_t>& b, uint32_t v) {
    put16(b, v & 0xffff);
    put16(b, v >> 16);
}
void put64(std::vector<uint8_t>& b, uint64_t v) {
    put32(b, static_cast<uint32_t>(v));
    put32(b, static_cast<uint32_t>(v >> 32));
}

struct In {
    std::string name;
    std::string data;
    bool deflate = false;
};

std::string raw_deflate(const std::string& s) {
    z_stream zs{};
    deflateInit2(&zs, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    std::string out(deflateBound(&zs, static_cast<uLong>(s.size())), '\0');
    zs.next_in   = reinterpret_cast<Bytef*>(const_cast<char*>(s.data()));
    zs.avail_in  = static_cast<uInt>(s.size());
    zs.next_out  = reinterpret_cast<Bytef*>(out.data());
    zs.avail_out = static_cast<uInt>(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}

// zip64: every size/offset in the central directory goes through the ZIP64 extra field and the
// ZIP64 end records, as a >4 GB pack would have them.
void write_zip(const fs::path& path, const std::vector<In>& files, bool zip64, bool corruptFirst = false) {
    std::vector<uint8_t> b, cd;
    for (size_t i = 0; i < files.size(); ++i) {
        const In& f            = files[i];
        std::string payload    = f.deflate ? raw_deflate(f.data) : f.data;
        const uint32_t crc     = crc32(0, reinterpret_cast<const Bytef*>(f.data.data()), static_cast<uInt>(f.data.size()));
        if (corruptFirst && i == 0 && !payload.empty()) {
            payload[payload.size() / 2] ^= 0x5a;
        }
        const uint64_t offset = b.size();
        put32(b, 0x04034b50);
        put16(b, 20);
        put16(b, 0);
        put16(b, f.deflate ? 8 : 0);
        put32(b, 0);
        put32(b, crc);
        put32(b, static_cast<uint32_t>(payload.size()));
        put32(b, static_cast<uint32_t>(f.data.size()));
        put16(b, static_cast<uint32_t>(f.name.size()));
        put16(b, 0);
        b.insert(b.end(), f.name.begin(), f.name.end());
        b.insert(b.end(), payload.begin(), payload.end());

        put32(cd, 0x02014b50);
        put16(cd, 45);
        put16(cd, 45);
        put16(cd, 0);
        put16(cd, f.deflate ? 8 : 0);
        put32(cd, 0);
        put32(cd, crc);
        put32(cd, zip64 ? 0xFFFFFFFFu : static_cast<uint32_t>(payload.size()));
        put32(cd, zip64 ? 0xFFFFFFFFu : static_cast<uint32_t>(f.data.size()));
        put16(cd, static_cast<uint32_t>(f.name.size()));
        put16(cd, zip64 ? 28 : 0);
        put16(cd, 0);
        put16(cd, 0);
        put16(cd, 0);
        put32(cd, 0);
        put32(cd, zip64 ? 0xFFFFFFFFu : static_cast<uint32_t>(offset));
        cd.insert(cd.end(), f.name.begin(), f.name.end());
        if (zip64) {
            put16(cd, 0x0001);
            put16(cd, 24);
            put64(cd, f.data.size());
            put64(cd, payload.size());
            put64(cd, offset);
        }
    }
    const uint64_t cdOffset = b.size();
    b.insert(b.end(), cd.begin(), cd.end());
    if (zip64) {
        const uint64_t z64 = b.size();
        put32(b, 0x06064b50);
        put64(b, 44);
        put16(b, 45);
        put16(b, 45);
        put32(b, 0);
        put32(b, 0);
        put64(b, files.size());
        put64(b, files.size());
        put64(b, cd.size());
        put64(b, cdOffset);
        put32(b, 0x07064b50);
        put32(b, 0);
        put64(b, z64);
        put32(b, 1);
    }
    put32(b, 0x06054b50);
    put16(b, 0);
    put16(b, 0);
    put16(b, zip64 ? 0xFFFF : static_cast<uint32_t>(files.size()));
    put16(b, zip64 ? 0xFFFF : static_cast<uint32_t>(files.size()));
    put32(b, zip64 ? 0xFFFFFFFFu : static_cast<uint32_t>(cd.size()));
    put32(b, zip64 ? 0xFFFFFFFFu : static_cast<uint32_t>(cdOffset));
    put16(b, 0);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), b.size());
}

std::string read_file(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

void run(bool zip64, const fs::path& dir) {
    std::string big;
    for (int i = 0; i < 300000; ++i) {
        big += static_cast<char>('a' + (i * 7) % 26);
    }
    const std::vector<In> files{
        {"Pack/GPVE01/font/tex1_128x128_29dd9feeb78cf8ff_2.png", "stored-bytes", false},
        {"Pack/GPVE01/big/tex1_64x64_0123456789abcdef_14.dds", big, true},
        {"Pack/readme.txt", "hello", true},
    };
    const fs::path zipPath = dir / (zip64 ? "t64.zip" : "t.zip");
    write_zip(zipPath, files, zip64);

    std::vector<mppm::zip::Entry> entries;
    std::string error;
    CHECK(mppm::zip::list(zipPath, entries, error));
    CHECK(entries.size() == 3);
    if (entries.size() != 3) {
        return;
    }
    CHECK(entries[1].size == big.size());
    CHECK(entries[1].method == 8);
    uint64_t lastProgress = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        const fs::path out = dir / (zip64 ? "out64" : "out") / mppm::zip::safe_relative_path(entries[i].name);
        CHECK(mppm::zip::extract(zipPath, entries[i], out, 0,
            [&](uint64_t done) {
                lastProgress = done;
                return true;
            },
            error));
        CHECK(read_file(out) == files[i].data);
    }
    CHECK(lastProgress == entries[2].compressedSize);

    // A canceled extract stops with "canceled".
    CHECK(!mppm::zip::extract(zipPath, entries[1], dir / "cancel.bin", 0, [](uint64_t) { return false; }, error));
    CHECK(error == "canceled");

    // A damaged entry fails its checksum.
    const fs::path bad = dir / (zip64 ? "bad64.zip" : "bad.zip");
    write_zip(bad, {{"tex1_8x8_0000000000000001_0.png", big, false}}, zip64, true);
    CHECK(mppm::zip::list(bad, entries, error));
    CHECK(!mppm::zip::extract(bad, entries[0], dir / "bad.bin", 0, {}, error));
    CHECK(error.find("checksum") != std::string::npos);
}

} // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "mppm_zip_extract_test";
    fs::remove_all(dir);
    fs::create_directories(dir);

    run(false, dir);
    run(true, dir);

    std::vector<mppm::zip::Entry> entries;
    std::string error;
    std::ofstream(dir / "notzip.bin") << "this is not a zip archive at all, just text";
    CHECK(!mppm::zip::list(dir / "notzip.bin", entries, error));

    CHECK(mppm::zip::safe_relative_path("../x.png").empty());
    CHECK(mppm::zip::safe_relative_path("a/../../x.png").empty());
    CHECK(mppm::zip::safe_relative_path("C:/x.png").empty());
    CHECK(mppm::zip::safe_relative_path("/abs/x.png") == fs::path("abs") / "x.png");
    CHECK(mppm::zip::safe_relative_path("a\\b/./c.png") == fs::path("a") / "b" / "c.png");

    fs::remove_all(dir);
    std::printf(sFailures == 0 ? "zip_extract_test: all passed\n" : "zip_extract_test: %d failure(s)\n", sFailures);
    return sFailures == 0 ? 0 : 1;
}
