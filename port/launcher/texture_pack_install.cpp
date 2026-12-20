#include "texture_pack_install.hpp"

#include "texture_packs.hpp"
#include "zip_extract.hpp"
#include "p2_data_dir.hpp"
#include "settings.hpp"

#include <dolphin/gx/GXStruct.h>
#include <aurora/texture.hpp>
#include <borealis/http.hpp>
#include <borealis/io.hpp>
#include <borealis/task.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <optional>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <map>
#include <string_view>
#include <system_error>

namespace mppm::texture_packs {
namespace {

namespace fs = std::filesystem;

// ---- The one place to edit for a new pack version. ----
constexpr std::array kChoices{
    PackChoice{"1080p", "1080p",
        "https://download.henrikomagnifico.dev/PIKMIN2_4K/Pikmin%202%204K%20(1080p)%201.5.0a.zip"},
    PackChoice{"4k", "4K",
        "https://download.henrikomagnifico.dev/PIKMIN2_4K/Pikmin%202%204K%20(4K)%201.5.0a.zip"},
};
constexpr PackManifest kManifest{
    .title      = "Pikmin 2 4K Texture Pack",
    .author     = "Henriko Magnifico",
    .version    = "1.5.0a",
    .gameId     = "GPVE01",
    .pageUrl    = "https://henrikomagnifico.com/pikmin-2-4k-texture-pack",
    .supportUrl = "https://www.patreon.com/henrikomagnifico",
    .choices    = kChoices,
};

fs::path data_root() {
    const std::string& dir = mppm::data_dir_utf8();
    return dir.empty() ? fs::path(".") : borealis::io::fs_path_from_utf8(dir);
}
fs::path textures_root() { return data_root() / "textures"; }
fs::path download_dir() { return textures_root() / ".download"; }
fs::path staging_dir() { return textures_root() / ".staging"; }

// The file name at the end of a URL, %-decoded, for the download on disk.
std::string url_file_name(std::string_view url) {
    const size_t slash = url.rfind('/');
    std::string_view raw = slash == std::string_view::npos ? url : url.substr(slash + 1);
    std::string out;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size()) {
            out.push_back(static_cast<char>(std::stoi(std::string(raw.substr(i + 1, 2)), nullptr, 16)));
            i += 2;
        } else {
            out.push_back(raw[i]);
        }
    }
    for (char& c : out) {
        if (c == '/' || c == '\\' || c == ':') {
            c = '_';
        }
    }
    return out.empty() ? std::string("pack.zip") : out;
}

// A texture file Aurora will load: tex1_* .png/.dds that parses, or one of its _mipN sidecars.
bool is_texture_file(const std::string& fileName) {
    if (aurora::texture::parse_replacement_filename(fileName).has_value()) {
        return true;
    }
    const size_t dot = fileName.rfind('.');
    if (dot == std::string::npos) {
        return false;
    }
    const size_t mip = fileName.rfind("_mip", dot);
    if (mip == std::string::npos || mip + 4 >= dot) {
        return false;
    }
    for (size_t i = mip + 4; i < dot; ++i) {
        if (fileName[i] < '0' || fileName[i] > '9') {
            return false;
        }
    }
    return aurora::texture::parse_replacement_filename(fileName.substr(0, mip) + fileName.substr(dot)).has_value();
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// Where an entry goes under the staging folder: the part after a "<GameID>/" folder when the
// archive has one (Dolphin packs: "GPVE01/...", "Load/Textures/GPVE01/..."), else the whole path.
fs::path staged_path(const std::string& name, std::string_view gameId) {
    const fs::path rel = zip::safe_relative_path(name);
    if (rel.empty()) {
        return {};
    }
    fs::path out;
    bool afterId = false;
    for (const auto& part : rel) {
        const std::string partName = borealis::io::fs_path_to_string(part);
        // Dolphin takes the full ID (GPVE01) or the region-free 3-letter one (GPV).
        if (!afterId && (iequals(partName, gameId) || iequals(partName, gameId.substr(0, 3)))) {
            afterId = true;
            out.clear();
            continue;
        }
        out /= part;
    }
    return out;
}

// Width, height and mip count from a .dds or .png header.
struct ImageInfo {
    uint32_t width = 0, height = 0, mips = 1;
};
std::optional<ImageInfo> read_image_info(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    uint8_t h[32] = {};
    if (!f.read(reinterpret_cast<char*>(h), sizeof(h))) {
        return std::nullopt;
    }
    const auto le32 = [&](int o) { return uint32_t(h[o]) | uint32_t(h[o + 1]) << 8 | uint32_t(h[o + 2]) << 16 | uint32_t(h[o + 3]) << 24; };
    const auto be32 = [&](int o) { return uint32_t(h[o]) << 24 | uint32_t(h[o + 1]) << 16 | uint32_t(h[o + 2]) << 8 | uint32_t(h[o + 3]); };
    if (std::memcmp(h, "DDS ", 4) == 0) {
        const uint32_t flags = le32(8);
        return ImageInfo{le32(16), le32(12), (flags & 0x20000) != 0 ? std::max(le32(28), 1u) : 1u};
    }
    if (std::memcmp(h, "\x89PNG", 4) == 0) {
        return ImageInfo{be32(16), be32(20), 1};
    }
    return std::nullopt;
}

// Drops the _mipN sidecars Aurora (and Dolphin) would refuse: a level whose size is not the base
// size halved N times, and every level after it, or all of them when the base file carries its own
// mips. Both stop at the first bad level and log it every time the texture loads; packs ship such
// files (Pikmin 2 4K 1.5.0a: ~1400 _mip3+ files at the original size), so removing them here keeps
// the same picture, saves disk space and keeps the log quiet. Returns the number of files removed.
uint64_t prune_unusable_mips(const fs::path& root, borealis::TaskContext& ctx) {
    uint64_t removed = 0;
    std::error_code ec;
    std::vector<fs::path> bases;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_regular_file() &&
            aurora::texture::parse_replacement_filename(borealis::io::fs_path_to_string(it->path().filename()))) {
            bases.push_back(it->path());
        }
    }
    for (const fs::path& basePath : bases) {
        if (ctx.cancel_requested()) {
            break;
        }
        const auto base   = read_image_info(basePath);
        const fs::path ext = basePath.extension();
        const std::string stem = borealis::io::fs_path_to_string(basePath.stem());
        bool bad = !base.has_value() || base->mips > 1;
        for (uint32_t level = 1; level < 32; ++level) {
            fs::path mip = basePath.parent_path() / borealis::io::fs_path_from_utf8(fmt::format("{}_mip{}", stem, level));
            mip += ext;
            if (!fs::exists(mip, ec)) {
                break;
            }
            if (!bad) {
                const auto info = read_image_info(mip);
                bad = !info || info->width != std::max(base->width >> level, 1u) ||
                      info->height != std::max(base->height >> level, 1u);
            }
            if (bad && fs::remove(mip, ec)) {
                ++removed;
            }
        }
    }
    return removed;
}

struct ExtractResult {
    bool ok = false;
    bool canceled = false;
    std::string error;
    uint64_t files = 0;
};

ExtractResult extract_pack(const fs::path& archive, const fs::path& staging, std::string gameId,
    borealis::TaskContext& ctx) {
    ExtractResult res;
    std::vector<zip::Entry> entries;
    if (!zip::list(archive, entries, res.error)) {
        return res;
    }
    uint64_t totalCompressed = 0;
    uint64_t totalSize       = 0;
    std::vector<const zip::Entry*> wanted;
    for (const auto& e : entries) {
        if (e.directory) {
            continue;
        }
        const fs::path rel = staged_path(e.name, gameId);
        if (rel.empty() || !is_texture_file(borealis::io::fs_path_to_string(rel.filename()))) {
            continue; // readme, Ishiiruka material maps, shaders, ...
        }
        wanted.push_back(&e);
        totalCompressed += e.compressedSize;
        totalSize += e.size;
    }
    if (wanted.empty()) {
        res.error = "the archive has no Dolphin texture files in it";
        return res;
    }
    std::error_code ec;
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    const auto space = fs::space(staging, ec);
    if (!ec && space.available < totalSize + (uint64_t{256} << 20)) {
        res.error = fmt::format("not enough disk space: the pack needs {} and {} is free",
            format_bytes(totalSize), format_bytes(space.available));
        return res;
    }

    uint64_t base = 0;
    ctx.report_progress(0, totalCompressed);
    for (const zip::Entry* e : wanted) {
        const auto progress = [&](uint64_t done) {
            ctx.report_progress(done, totalCompressed);
            return !ctx.cancel_requested();
        };
        if (!zip::extract(archive, *e, staging / staged_path(e->name, gameId), base, progress, res.error)) {
            res.canceled = ctx.cancel_requested();
            fs::remove_all(staging, ec);
            return res;
        }
        base += e->compressedSize;
        ++res.files;
    }
    const uint64_t pruned = prune_unusable_mips(staging, ctx);
    if (ctx.cancel_requested()) {
        res.canceled = true;
        fs::remove_all(staging, ec);
        return res;
    }
    if (pruned != 0) {
        std::fprintf(stderr, "mppm: texture pack: skipped %llu mip files of the wrong size\n",
            static_cast<unsigned long long>(pruned));
    }
    res.files -= std::min(res.files, pruned);
    res.ok = true;
    return res;
}

// ---- Size probes (HEAD) ----

struct Probe {
    borealis::Task<borealis::http::Result> task;
    std::optional<uint64_t> size;
    bool done = false;
};
std::map<std::string, Probe> sProbes;

// ---- The running install ----

struct Install {
    Phase phase = Phase::Idle;
    std::string url;
    fs::path archive;
    bool deleteArchive = true; // false for a file the player picked
    borealis::Task<borealis::http::Result> download;
    borealis::Task<ExtractResult> extract;
    Status status;
};
Install sInstall;

void fail(std::string message) {
    sInstall.phase          = Phase::Failed;
    sInstall.status.phase   = Phase::Failed;
    sInstall.status.message = std::move(message);
    std::fprintf(stderr, "mppm: texture pack install failed: %s\n", sInstall.status.message.c_str());
}

std::string http_failure(const borealis::http::Result& r) {
    using borealis::http::Error;
    if (r.error == Error::None) {
        if (r.response.statusCode == 404 || r.response.statusCode == 410) {
            return fmt::format("The pack was not found on the server (HTTP {}). The author may have released a "
                               "new version: check for a {} update, or get it from the pack's page.",
                r.response.statusCode, "Moonsprout");
        }
        return fmt::format("The server answered HTTP {}. Try again later.", r.response.statusCode);
    }
    switch (r.error) {
    case Error::Timeout:
        return "The download timed out. Check your connection and try again; it will continue where it "
               "stopped.";
    case Error::Io:
        return "Could not write the download to disk (" + r.message + "). Is the disk full?";
    case Error::NoBackend:
        return "Downloads are not available on this system.";
    default:
        return "The download failed: " + (r.message.empty() ? std::string("network error") : r.message) +
               ". Try again; it will continue where it stopped.";
    }
}

void begin_extract() {
    sInstall.phase        = Phase::Extracting;
    sInstall.status.phase = Phase::Extracting;
    sInstall.status.done  = 0;
    sInstall.status.total = 0;
    fs::path archive      = sInstall.archive;
    fs::path staging      = staging_dir();
    std::string gameId    = kManifest.gameId;
    sInstall.extract      = borealis::spawn([archive, staging, gameId](borealis::TaskContext& ctx) {
        return extract_pack(archive, staging, gameId, ctx);
    });
}

// Main thread: swap the staged pack in.
void finish_install(const ExtractResult& res) {
    sInstall.phase        = Phase::Installing;
    sInstall.status.phase = Phase::Installing;
    const fs::path target = pack_dir(kManifest.gameId);
    std::error_code ec;

    suspend(); // Aurora reads pack files lazily: nothing may point into the folder being moved
    if (fs::exists(target, ec)) {
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::tm tm{};
#if defined(_WIN32)
        localtime_s(&tm, &now);
#else
        localtime_r(&now, &tm);
#endif
        std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
        fs::path backup = target;
        backup += fmt::format(".backup-{}", stamp);
        fs::rename(target, backup, ec);
        if (ec) {
            resume();
            fail("Could not move the old texture folder aside: " + ec.message());
            return;
        }
        std::fprintf(stderr, "mppm: texture pack: previous pack moved to '%s'\n",
            borealis::io::fs_path_to_string(backup).c_str());
    }
    fs::create_directories(target.parent_path(), ec);
    fs::rename(staging_dir(), target, ec);
    if (ec) {
        resume();
        fail("Could not move the pack into place: " + ec.message());
        return;
    }
    if (sInstall.deleteArchive) {
        fs::remove(sInstall.archive, ec);
        fs::path meta = sInstall.archive;
        meta += ".borealis-resume.json";
        fs::remove(meta, ec);
    }
    std::fprintf(stderr, "mppm: texture pack: installed %llu textures into '%s'\n",
        static_cast<unsigned long long>(res.files), borealis::io::fs_path_to_string(target).c_str());
    settings().video.texturePacks.set(true);
    resume(); // loads the new pack when a game is running
    sInstall.phase        = Phase::Done;
    sInstall.status.phase = Phase::Done;
}

bool running() {
    return sInstall.phase == Phase::Downloading || sInstall.phase == Phase::Extracting ||
           sInstall.phase == Phase::Installing;
}

} // namespace

const PackManifest& manifest() { return kManifest; }

std::optional<uint64_t> choice_size(const PackChoice& choice) {
    auto [it, inserted] = sProbes.try_emplace(choice.url);
    Probe& probe        = it->second;
    if (inserted) {
        probe.task = borealis::http::start({.method = borealis::http::Method::Head, .url = choice.url});
    }
    if (!probe.done && probe.task.ready()) {
        probe.done = true;
        try {
            if (auto r = probe.task.try_take(); r && r->error == borealis::http::Error::None &&
                                                r->response.statusCode >= 200 && r->response.statusCode < 300) {
                for (const auto& h : r->response.headers) {
                    if (iequals(h.name, "Content-Length")) {
                        probe.size = std::stoull(h.value);
                    }
                }
            }
        } catch (...) {
        }
    }
    return probe.size;
}

void start_install(const PackChoice& choice) {
    if (running()) {
        return;
    }
    // Test hook (raw environment, like MPPM_TEST_PAD): install this local zip instead of downloading.
    if (const char* local = std::getenv("MPPM_TEXTURE_PACK_ZIP"); local != nullptr && local[0] != '\0') {
        start_install_from_file(local);
        return;
    }

    sInstall        = {};
    sInstall.url    = choice.url;
    sInstall.status = {.phase = Phase::Downloading};
    sInstall.phase  = Phase::Downloading;

    std::error_code ec;
    fs::create_directories(download_dir(), ec);
    sInstall.archive = download_dir() / borealis::io::fs_path_from_utf8(url_file_name(choice.url));
    // A download needs room for the zip and, later, the unpacked copy.
    if (auto size = choice_size(choice)) {
        const auto space = fs::space(download_dir(), ec);
        uint64_t have    = 0;
        if (fs::exists(sInstall.archive, ec)) {
            have = fs::file_size(sInstall.archive, ec);
        }
        const uint64_t need = (*size - std::min(*size, have)) + *size + (uint64_t{256} << 20);
        if (!ec && space.available < need) {
            fail(fmt::format("Not enough disk space: downloading and unpacking this pack needs about {} free, "
                             "and {} is free.",
                format_bytes(need), format_bytes(space.available)));
            return;
        }
    }
    sInstall.download = borealis::http::start({
        .url          = choice.url,
        .downloadTo   = sInstall.archive,
        .connectTimeout = std::chrono::milliseconds(15000),
        .idleTimeout  = std::chrono::milliseconds(30000),
    });
}

void start_install_from_file(const std::string& zipPathUtf8) {
    if (running()) {
        return;
    }
    sInstall               = {};
    sInstall.archive       = borealis::io::fs_path_from_utf8(zipPathUtf8);
    sInstall.deleteArchive = false;
    begin_extract();
}

void cancel_install() {
    if (sInstall.phase == Phase::Downloading) {
        sInstall.download.cancel();
    } else if (sInstall.phase == Phase::Extracting) {
        sInstall.extract.cancel();
    }
}

Status poll_install() {
    if (sInstall.phase == Phase::Downloading && sInstall.download) {
        const auto p          = sInstall.download.progress();
        sInstall.status.done  = p.completed;
        sInstall.status.total = p.total.value_or(0);
        if (sInstall.download.ready()) {
            std::optional<borealis::http::Result> r;
            try {
                r = sInstall.download.try_take();
            } catch (const std::exception& e) {
                fail(std::string("The download failed: ") + e.what());
                return sInstall.status;
            }
            if (!r) {
                fail("The download failed.");
            } else if (r->error == borealis::http::Error::Canceled) {
                sInstall.phase        = Phase::Canceled;
                sInstall.status.phase = Phase::Canceled;
            } else if (r->error != borealis::http::Error::None || r->response.statusCode < 200 ||
                       r->response.statusCode >= 300) {
                std::error_code ec;
                if (r->response.statusCode >= 400) {
                    fs::remove(sInstall.archive, ec); // an error page, not part of the pack
                }
                fail(http_failure(*r));
            } else {
                begin_extract();
            }
        }
    } else if (sInstall.phase == Phase::Extracting && sInstall.extract) {
        const auto p          = sInstall.extract.progress();
        sInstall.status.done  = p.completed;
        sInstall.status.total = p.total.value_or(0);
        if (sInstall.extract.ready()) {
            std::optional<ExtractResult> r;
            try {
                r = sInstall.extract.try_take();
            } catch (const std::exception& e) {
                fail(std::string("Unpacking failed: ") + e.what());
                return sInstall.status;
            }
            if (r && r->ok) {
                finish_install(*r);
            } else if (r && r->canceled) {
                sInstall.phase        = Phase::Canceled;
                sInstall.status.phase = Phase::Canceled;
            } else {
                std::error_code ec;
                if (sInstall.deleteArchive) {
                    fs::remove(sInstall.archive, ec); // damaged: the next try downloads it again
                }
                fail("Could not unpack the pack: " + (r ? r->error : std::string("unknown error")) + ".");
            }
        }
    }
    return sInstall.status;
}

void reset_install() {
    if (!running()) {
        sInstall = {};
    }
}

std::string format_bytes(uint64_t bytes) {
    const double b = static_cast<double>(bytes);
    if (b >= 1e9) {
        return fmt::format("{:.1f} GB", b / 1e9);
    }
    if (b >= 1e6) {
        return fmt::format("{:.0f} MB", b / 1e6);
    }
    return fmt::format("{:.0f} KB", b / 1e3);
}

} // namespace mppm::texture_packs
