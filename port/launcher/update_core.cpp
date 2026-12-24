#include "update_core.hpp"

#include "../mods/pure/sha256.hpp"
#include "process_args.hpp"
#include "zip_extract.hpp"

#include <borealis/io.hpp>
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace mppm::launcher::update_core {
namespace {

using borealis::io::fs_path_from_utf8;
using borealis::io::fs_path_to_string;

constexpr uint64_t kMaxUnpacked = uint64_t{2} << 30; // far above any release; stops a damaged size field
constexpr std::string_view kPackageFolder = "Moonsprout";
constexpr std::string_view kJournalHeader = "moonsprout-update 1";

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_alnum(char c) { return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool present(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

bool rename_retry(const fs::path& from, const fs::path& to, int retryMs, std::string& error) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(retryMs);
    for (;;) {
        std::error_code ec;
        fs::rename(from, to, ec);
        if (!ec) {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            error = "could not move " + fs_path_to_string(from) + ": " + ec.message();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

// Puts what was written to a file (or, except on Windows, a folder's entries) on the disk itself, so that
// a power cut after this cannot leave an empty file.
bool flush(const fs::path& path) {
#if defined(_WIN32)
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    const bool ok = FlushFileBuffers(h) != FALSE;
    CloseHandle(h);
    return ok;
#else
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const bool ok = fsync(fd) == 0;
    close(fd);
    return ok;
#endif
}

void flush_folder(const fs::path& path) {
#if !defined(_WIN32)
    flush(path);
#else
    (void)path; // NTFS keeps its own journal of the entries
#endif
}

// Moves `live` to `keep` and `from` to `live`. A file is never missing in between: `keep` starts as a
// second name (hard link) for it, and `from` then replaces it in one step. That also works for a program or
// DLL in use on Windows. Folders, and file systems without links, take two renames.
bool exchange(const fs::path& from, const fs::path& live, const fs::path& keep, int retryMs, std::string& error) {
    std::error_code ec;
    if (fs::is_regular_file(fs::symlink_status(from, ec)) && fs::is_regular_file(fs::symlink_status(live, ec))) {
        fs::create_hard_link(live, keep, ec);
        if (!ec) {
            std::string ignored;
            if (borealis::io::atomic_replace(from, live, ignored)) {
                return true;
            }
            fs::remove(keep, ec);
            if (ec) {
                error = "could not replace " + fs_path_to_string(live) + ": " + ignored;
                return false;
            }
        }
    }
    if (!rename_retry(live, keep, retryMs, error)) {
        return false;
    }
    if (rename_retry(from, live, retryMs, error)) {
        return true;
    }
    std::string ignored; // what was there is better than nothing
    rename_retry(keep, live, retryMs, ignored);
    return false;
}

bool same_name(const fs::path& a, const fs::path& b) {
#if defined(_WIN32)
    return lower(fs_path_to_string(a)) == lower(fs_path_to_string(b)); // the player may have changed the case
#else
    return a == b;
#endif
}

// The program goes last and the libraries it needs to start go right before it, so that a machine that stops
// in the middle of the swap most likely still has a program that starts, and then rolls back.
void sort_items(const Layout& layout, std::vector<Item>& items) {
    const auto rank = [&](const Item& item) {
        const fs::path name = fs_path_from_utf8(item.name);
        return same_name(name, layout.program) ? 2 : lower(fs_path_to_string(name.extension())) == ".dll" ? 1 : 0;
    };
    std::ranges::sort(items, [&](const Item& a, const Item& b) {
        return std::pair(rank(a), std::string_view(a.name)) < std::pair(rank(b), std::string_view(b.name));
    });
}

const char* stage_id(Stage stage) {
    switch (stage) {
    case Stage::Ready: return "ready";
    case Stage::Swapping: return "swapping";
    case Stage::Trial: return "trial";
    case Stage::Confirmed: return "confirmed";
    case Stage::RolledBack: return "rolledback";
    case Stage::None: break;
    }
    return "none";
}

Stage stage_from_id(std::string_view id) {
    for (const Stage s : {Stage::Ready, Stage::Swapping, Stage::Trial, Stage::Confirmed, Stage::RolledBack}) {
        if (id == stage_id(s)) {
            return s;
        }
    }
    return Stage::None;
}

// A package entry's place under new/: the path below "Moonsprout/". `skip` for the folder itself and
// for files an update leaves out.
bool place_entry(const std::string& name, fs::path& out, bool& skip, std::string& error) {
    skip = false;
    const bool rooted = !name.empty() && (name.front() == '/' || name.front() == '\\');
    const fs::path rel = rooted ? fs::path{} : zip::safe_relative_path(name);
    const auto unsafe = [&] {
        error = "the package has an unsafe path in it (" + name + ")";
        return false;
    };
    if (rel.empty()) {
        return unsafe();
    }
    auto part = rel.begin();
    if (fs_path_to_string(*part) != kPackageFolder) {
        return unsafe();
    }
    out.clear();
    for (++part; part != rel.end(); ++part) {
        const std::string p = fs_path_to_string(*part);
        // Windows drops trailing dots and spaces, which would make two names one file.
        if (p.back() == '.' || p.back() == ' ' ||
            std::ranges::any_of(p, [](char c) { return static_cast<unsigned char>(c) < 0x20; })) {
            return unsafe();
        }
        out /= *part;
    }
    if (out.empty()) {
        skip = true;
        return true;
    }
    const std::string top = lower(fs_path_to_string(*out.begin()));
    if (top == "portable.txt") {
        skip = true;
        return true;
    }
    if (top == "data" || top.front() == '.') {
        error = "the package would replace \"" + top + "\"";
        return false;
    }
    return true;
}

bool unpack_zip(const fs::path& archive, const fs::path& dest, const KeepGoing& keepGoing, std::string& error) {
    std::vector<zip::Entry> entries;
    if (!zip::list(archive, entries, error)) {
        return false;
    }
    uint64_t total = 0;
    for (const auto& e : entries) {
        if (e.size > kMaxUnpacked || (total += e.size) > kMaxUnpacked) {
            error = "the package is too large";
            return false;
        }
    }
    std::error_code ec;
    if (const auto space = fs::space(dest, ec); !ec && space.available < total + (uint64_t{64} << 20)) {
        error = "there is not enough free disk space";
        return false;
    }
    for (const auto& e : entries) {
        fs::path rel;
        bool skip = false;
        if (!place_entry(e.name, rel, skip, error)) {
            return false;
        }
        if (skip) {
            continue;
        }
        if (e.directory) {
            fs::create_directories(dest / rel, ec);
            continue;
        }
        if (present(dest / rel)) {
            error = "the package lists " + e.name + " twice";
            return false;
        }
        if (!zip::extract(archive, e, dest / rel, 0, [&](uint64_t) { return !keepGoing || keepGoing(); }, error)) {
            return false;
        }
    }
    return true;
}

// The tar.gz package-linux.sh makes with GNU tar: plain files and folders, long names as 'L' or pax
// 'path' records. Links and devices are refused.
bool unpack_tar_gz(const fs::path& archive, const fs::path& dest, const KeepGoing& keepGoing, std::string& error) {
#if defined(_WIN32)
    const std::unique_ptr<gzFile_s, int (*)(gzFile)> gz(gzopen_w(archive.c_str(), "rb"), gzclose);
#else
    const std::unique_ptr<gzFile_s, int (*)(gzFile)> gz(gzopen(archive.c_str(), "rb"), gzclose);
#endif
    const auto damaged = [&] {
        error = "the package is damaged";
        return false;
    };
    if (!gz) {
        return damaged();
    }
    const auto read_exact = [&](void* buf, size_t len) {
        return gzread(gz.get(), buf, static_cast<unsigned>(len)) == static_cast<int>(len);
    };
    const auto octal = [](const char* p, size_t n, uint64_t& out) {
        out = 0;
        size_t i = 0;
        while (i < n && p[i] == ' ') {
            ++i;
        }
        bool any = false;
        for (; i < n && p[i] >= '0' && p[i] <= '7'; ++i) {
            out = out * 8 + static_cast<uint64_t>(p[i] - '0');
            any = true;
        }
        return any && (i == n || p[i] == '\0' || p[i] == ' ');
    };
    std::vector<char> buf(size_t{1} << 18);
    std::string longName;
    uint64_t total = 0;
    for (;;) {
        char h[512];
        if (!read_exact(h, sizeof(h))) {
            return damaged();
        }
        if (std::ranges::all_of(h, [](char c) { return c == '\0'; })) {
            // The end marker. Read on to the end of the stream, so zlib checks its CRC.
            int n = 0;
            while ((n = gzread(gz.get(), buf.data(), static_cast<unsigned>(buf.size()))) > 0) {
            }
            int code = Z_OK;
            gzerror(gz.get(), &code);
            return n == 0 && (code == Z_OK || code == Z_STREAM_END) ? true : damaged();
        }
        uint64_t size = 0;
        uint64_t mode = 0;
        uint64_t want = 0;
        uint64_t sum = 0;
        for (size_t i = 0; i < sizeof(h); ++i) {
            sum += i >= 148 && i < 156 ? ' ' : static_cast<unsigned char>(h[i]);
        }
        if (!octal(h + 124, 12, size) || !octal(h + 100, 8, mode) || !octal(h + 148, 8, want) || sum != want) {
            return damaged();
        }
        if (size > kMaxUnpacked || (total += size) > kMaxUnpacked) {
            error = "the package is too large";
            return false;
        }
        const char type = h[156];
        const uint64_t padding = (512 - size % 512) % 512;
        if (type == 'L' || type == 'x' || type == 'g') {
            if (size > (1u << 16)) {
                return damaged();
            }
            std::string record(static_cast<size_t>(size + padding), '\0');
            if (!read_exact(record.data(), record.size())) {
                return damaged();
            }
            record.resize(static_cast<size_t>(size));
            if (type == 'L') {
                longName = record.c_str();
            } else if (type == 'x') { // "<length> path=<name>\n"
                for (size_t p = 0; p < record.size();) {
                    const size_t space = record.find(' ', p);
                    size_t len = 0;
                    for (size_t i = p; i < space && i < record.size() && is_digit(record[i]) && len < record.size(); ++i) {
                        len = len * 10 + static_cast<size_t>(record[i] - '0');
                    }
                    if (space == std::string::npos || len <= space - p + 1 || len > record.size() - p) {
                        return damaged();
                    }
                    const std::string_view kv(record.data() + space + 1, p + len - space - 2);
                    if (kv.starts_with("path=")) {
                        longName = kv.substr(5);
                    }
                    p += len;
                }
            }
            continue;
        }
        std::string name = longName;
        longName.clear();
        if (name.empty()) {
            const std::string base(h, strnlen(h, 100));
            const std::string prefix =
                std::memcmp(h + 257, "ustar\0", 6) == 0 ? std::string(h + 345, strnlen(h + 345, 155)) : std::string();
            name = prefix.empty() ? base : prefix + "/" + base;
        }
        if (type != '0' && type != '\0' && type != '5') {
            error = "the package has a link or a device in it (" + name + ")";
            return false;
        }
        fs::path rel;
        bool skip = false;
        if (!place_entry(name, rel, skip, error)) {
            return false;
        }
        std::error_code ec;
        std::ofstream out;
        if (type == '5') {
            if (!skip) {
                fs::create_directories(dest / rel, ec);
            }
        } else if (!skip) {
            if (present(dest / rel)) {
                error = "the package lists " + name + " twice";
                return false;
            }
            fs::create_directories((dest / rel).parent_path(), ec);
            out.open(dest / rel, std::ios::binary | std::ios::trunc);
            if (!out) {
                error = "could not write " + fs_path_to_string(dest / rel);
                return false;
            }
        }
        for (uint64_t left = size; left > 0;) {
            const size_t n = static_cast<size_t>(std::min<uint64_t>(left, buf.size()));
            if (!read_exact(buf.data(), n)) {
                return damaged();
            }
            if (out.is_open()) {
                out.write(buf.data(), static_cast<std::streamsize>(n));
            }
            left -= n;
            if (keepGoing && !keepGoing()) {
                error = "canceled";
                return false;
            }
        }
        if (padding != 0 && !read_exact(buf.data(), static_cast<size_t>(padding))) {
            return damaged();
        }
        if (out.is_open()) {
            out.close();
            if (!out) {
                error = "could not write " + fs_path_to_string(dest / rel) + " (disk full?)";
                return false;
            }
            fs::permissions(dest / rel, (mode & 0111) != 0 ? fs::perms{0755} : fs::perms{0644}, ec);
        }
    }
}

} // namespace

bool is_release_version(std::string_view v) {
    if (v.empty() || v.size() > 40) {
        return false;
    }
    size_t i = 0;
    for (int part = 0; part < 3; ++part) {
        const size_t start = i;
        while (i < v.size() && is_digit(v[i])) {
            ++i;
        }
        if (i == start || (part < 2 && (i >= v.size() || v[i++] != '.'))) {
            return false;
        }
    }
    if (i == v.size()) {
        return true;
    }
    if (v[i] != '-' || i + 1 == v.size()) {
        return false;
    }
    const std::string_view pre = v.substr(i + 1);
    return pre != "dev" && pre.back() != '.' && pre.find("..") == std::string_view::npos &&
           std::ranges::all_of(pre, [](char c) { return is_alnum(c) || c == '.'; });
}

bool is_prerelease_version(std::string_view v) {
    return is_release_version(v) && v.find('-') != std::string_view::npos;
}

std::string asset_name(Package package, std::string_view version) {
    const std::string base = "Moonsprout-" + std::string(version);
    switch (package) {
    case Package::WindowsZip: return base + "-windows-x64-portable.zip";
    case Package::LinuxTarball: return base + "-linux-x86_64.tar.gz";
    case Package::LinuxAppImage: return base + "-linux-x86_64.AppImage";
    case Package::None: break;
    }
    return {};
}

bool parse_digest(std::string_view digest, Sha256& out) {
    constexpr std::string_view kPrefix = "sha256:";
    if (!digest.starts_with(kPrefix) || digest.size() != kPrefix.size() + 64) {
        return false;
    }
    digest.remove_prefix(kPrefix.size());
    const auto nibble = [](char c) {
        return is_digit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    for (size_t i = 0; i < 32; ++i) {
        const int hi = nibble(digest[i * 2]);
        const int lo = nibble(digest[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = static_cast<uint8_t>(hi * 16 + lo);
    }
    return true;
}

bool hash_file(const fs::path& file, Sha256& out, const KeepGoing& keepGoing, std::string& error) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        error = "could not read the download";
        return false;
    }
    mods::pure::Sha256 sha;
    std::vector<char> buf(size_t{1} << 18);
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        sha.update(buf.data(), static_cast<size_t>(in.gcount()));
        if (keepGoing && !keepGoing()) {
            error = "canceled";
            return false;
        }
    }
    if (!in.eof()) {
        error = "could not read the download";
        return false;
    }
    out = sha.finish();
    return true;
}

Layout detect_layout(const fs::path& executable, const fs::path& appImage, const fs::path& appDir) {
    Layout layout;
    std::error_code ec;
#if defined(_WIN32) && defined(_M_X64)
    (void)appImage;
    (void)appDir;
    if (lower(fs_path_to_string(executable.filename())) == "moonsprout.exe") {
        layout.package = Package::WindowsZip;
    }
#elif defined(__linux__) && !defined(__ANDROID__) && defined(__x86_64__)
    if (!appImage.empty() && !appDir.empty()) {
        const fs::path rel = fs::weakly_canonical(executable, ec).lexically_relative(fs::weakly_canonical(appDir, ec));
        if (!rel.empty() && *rel.begin() != ".." && fs::is_regular_file(appImage, ec)) {
            const fs::path real = fs::canonical(appImage, ec); // a link (~/bin/moonsprout) stays a link
            if (!ec) {
                layout.package = Package::LinuxAppImage;
                layout.root    = real.parent_path();
                layout.program = real.filename();
            }
            return layout;
        }
    }
    if (executable.filename() == "moonsprout") {
        layout.package = Package::LinuxTarball;
    }
#else
    (void)appImage;
    (void)appDir;
#endif
    // The files every released folder has: never take an unrelated folder for one. An interrupted update can
    // have moved them, and then its journal is there.
    const fs::path root = executable.parent_path();
    const bool released = fs::is_regular_file(root / "recomplauncher.json", ec) && fs::is_directory(root / "res", ec);
    if (layout.package == Package::None ||
        !(released || fs::is_regular_file(root / kWorkFolder / "journal", ec))) {
        return {};
    }
    layout.root    = root;
    layout.program = executable.filename();
    return layout;
}

bool in_flatpak(const fs::path& infoFile) {
    std::error_code ec;
    return fs::is_regular_file(infoFile, ec);
}

std::string flatpak_steps(std::string_view version) {
    // The name tools/release/package-flatpak.sh gives the file.
    const std::string file = "Moonsprout-" + std::string(version) + "-linux-x86_64.flatpak";
    return "This is the Flatpak version, which can't replace itself. Download " + file +
           " from the release page, then install it with: flatpak install --user " + file;
}

bool can_write(const Layout& layout, std::string& error) {
    std::error_code ec;
    fs::create_directories(layout.work_dir(), ec);
    const fs::path a = layout.work_dir() / "write-test";
    const fs::path b = layout.root / ".moonsprout-write-test";
    bool ok = false;
    if (!ec) {
        std::ofstream(a, std::ios::binary) << "x";
        fs::rename(a, b, ec);
        ok = !ec;
        std::error_code ignored;
        fs::remove(a, ignored);
        fs::remove(b, ignored);
    }
    if (!ok) {
        error = "the folder " + fs_path_to_string(layout.root) + " can't be written to";
    }
    return ok;
}

Journal load_journal(const Layout& layout, std::string* error) {
    Journal j;
    std::ifstream in(layout.work_dir() / "journal", std::ios::binary);
    if (!in) {
        return j;
    }
    // One "key value" per line, ending with "end" so a cut-off file is recognised.
    std::string line;
    bool complete = false;
    const bool header = std::getline(in, line) && line == kJournalHeader;
    while (header && std::getline(in, line)) {
        const size_t space = line.find(' ');
        const std::string key = line.substr(0, space);
        const std::string value = space == std::string::npos ? std::string() : line.substr(space + 1);
        if (key == "stage") {
            j.stage = stage_from_id(value);
        } else if (key == "from") {
            j.from = value;
        } else if (key == "to") {
            j.to = value;
        } else if (key == "starts") {
            j.starts = std::atoi(value.c_str());
        } else if (key == "message") {
            j.message = value;
        } else if ((key == "replace" || key == "add") && !value.empty() &&
                   value.find_first_of("/\\:") == std::string::npos && value != "." && value != "..") {
            j.items.push_back({value, key == "replace"});
        } else if (key == "end") {
            complete = true;
        }
    }
    if (!complete || j.stage == Stage::None) {
        if (error != nullptr) {
            *error = "the update journal is damaged";
        }
        return {};
    }
    return j;
}

Journal journal_from_old(const Layout& layout) {
    Journal j;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(layout.work_dir() / "old", ec)) {
        j.items.push_back({fs_path_to_string(entry.path().filename()), true});
    }
    if (!j.items.empty()) {
        j.stage = Stage::Swapping;
        sort_items(layout, j.items);
    }
    return j;
}

bool save_journal(const Layout& layout, const Journal& j, std::string& error) {
    const fs::path temp = layout.work_dir() / "journal.tmp";
    std::string text(kJournalHeader);
    const auto line = [&](std::string_view key, std::string value) {
        std::ranges::replace_if(value, [](char c) { return c == '\n' || c == '\r'; }, ' ');
        text += '\n';
        text += key;
        text += ' ';
        text += value;
    };
    line("stage", stage_id(j.stage));
    line("from", j.from);
    line("to", j.to);
    line("starts", std::to_string(j.starts));
    if (!j.message.empty()) {
        line("message", j.message);
    }
    for (const Item& item : j.items) {
        line(item.had ? "replace" : "add", item.name);
    }
    text += "\nend\n";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (!out || !flush(temp)) {
            error = "could not write the update journal";
            return false;
        }
    }
    // Another process may be reading the old file for a moment.
    for (int i = 0;; ++i) {
        const fs::path file = layout.work_dir() / "journal";
        bool ok = borealis::io::atomic_replace(temp, file, error);
#if defined(_WIN32)
        // FAT and exFAT (a USB stick) don't have that kind of rename.
        ok = ok || MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
#endif
        if (ok) {
            flush_folder(layout.work_dir());
            return true;
        }
        if (i == 20) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

bool unpack(const Layout& layout, std::vector<Item>& items, const KeepGoing& keepGoing, std::string& error) {
    const fs::path work = layout.work_dir();
    const fs::path dest = work / "new";
    std::error_code ec;
    fs::remove_all(dest, ec);
    fs::create_directories(dest, ec);
    if (ec) {
        error = "could not make " + fs_path_to_string(dest) + ": " + ec.message();
        return false;
    }
    items.clear();
    if (layout.package == Package::LinuxAppImage) {
        // The package is the program. It keeps the player's file name, so shortcuts still work.
        fs::rename(work / "package", dest / layout.program, ec);
        if (!ec) {
            fs::permissions(dest / layout.program, fs::perms{0755}, ec);
        }
        if (ec) {
            error = "could not prepare the AppImage: " + ec.message();
            return false;
        }
    } else {
        const bool ok = layout.package == Package::WindowsZip ? unpack_zip(work / "package", dest, keepGoing, error)
                                                              : unpack_tar_gz(work / "package", dest, keepGoing, error);
        if (!ok) {
            return false;
        }
        if (!fs::is_directory(dest / "res", ec)) {
            error = "the package is not a complete copy of the game";
            return false;
        }
    }
    // On the disk before the journal says so: the checksum only covered the download.
    for (auto it = fs::recursive_directory_iterator(dest, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (keepGoing && !keepGoing()) {
            error = "canceled";
            return false;
        }
        if (it->is_directory()) {
            flush_folder(it->path());
        } else if (!flush(it->path())) {
            error = "could not write " + fs_path_to_string(it->path()) + " (disk full?)";
            return false;
        }
    }
    flush_folder(dest);
    if (!fs::is_regular_file(dest / layout.program, ec) || fs::file_size(dest / layout.program, ec) == 0) {
        error = "the package has no program in it";
        return false;
    }
    for (const auto& entry : fs::directory_iterator(dest, ec)) {
        items.push_back({fs_path_to_string(entry.path().filename()), false});
    }
    if (ec) {
        error = "could not list the package: " + ec.message();
        return false;
    }
    sort_items(layout, items);
    return true;
}

bool apply(const Layout& layout, Journal& j, int retryMs, std::string& error) {
    const fs::path work = layout.work_dir();
    std::error_code ec;
    for (Item& item : j.items) {
        const fs::path name = fs_path_from_utf8(item.name);
        item.had = present(layout.root / name);
        if (!present(work / "new" / name)) {
            error = "the downloaded files are incomplete";
            j.stage   = Stage::RolledBack;
            j.message = error;
            std::string ignored;
            save_journal(layout, j, ignored);
            return false;
        }
    }
    fs::remove_all(work / "old", ec);
    fs::create_directories(work / "old", ec);
    j.stage = Stage::Swapping;
    if (!save_journal(layout, j, error)) {
        j.stage = Stage::Ready; // nothing moved yet, and the journal still says so
        return false;
    }
    for (const Item& item : j.items) {
        const fs::path name = fs_path_from_utf8(item.name);
        const bool ok = item.had ? exchange(work / "new" / name, layout.root / name, work / "old" / name, retryMs, error)
                                 : rename_retry(work / "new" / name, layout.root / name, retryMs, error);
        if (!ok) {
            std::string rollbackError;
            if (!roll_back(layout, j, error, retryMs, rollbackError)) {
                error += "; " + rollbackError;
            }
            return false;
        }
    }
    flush_folder(work / "old");
    flush_folder(layout.root);
    j.stage  = Stage::Trial;
    j.starts = 0;
    if (!save_journal(layout, j, error)) {
        std::string rollbackError;
        roll_back(layout, j, error, retryMs, rollbackError);
        return false;
    }
    return true;
}

bool roll_back(const Layout& layout, Journal& j, const std::string& reason, int retryMs, std::string& error) {
    const fs::path work = layout.work_dir();
    std::error_code ec;
    fs::create_directories(work / "new", ec);
    bool ok = true;
    for (auto item = j.items.rbegin(); item != j.items.rend(); ++item) {
        const fs::path name = fs_path_from_utf8(item->name);
        const fs::path live = layout.root / name;
        const fs::path fresh = work / "new" / name;
        const fs::path saved = work / "old" / name;
        if (!item->had) {
            // The new entry is live once it has left new/, and only then may it be moved out.
            ok = (present(fresh) || !present(live) || rename_retry(live, fresh, retryMs, error)) && ok;
        } else if (!present(saved)) {
            continue; // not replaced yet, or already back
        } else if (!present(live)) {
            ok = rename_retry(saved, live, retryMs, error) && ok;
        } else if (fs::equivalent(live, saved, ec) && !ec) {
            fs::remove(saved, ec); // stopped between the two steps of exchange(): the old one is still live
        } else {
            fs::remove_all(fresh, ec); // a second name for `live`, from a rollback that was stopped
            ok = exchange(saved, live, fresh, retryMs, error) && ok;
        }
    }
    if (ok) {
        j.stage   = Stage::RolledBack;
        j.message = reason;
        std::string journalError;
        if (!save_journal(layout, j, journalError)) {
            std::fprintf(stderr, "mppm: update: %s\n", journalError.c_str());
            // Without a journal the next start only cleans up. An old one would undo it all again.
            fs::remove(work / "journal", ec);
            if (ec) {
                error = journalError;
                ok    = false;
            }
        }
    }
    return ok;
}

void clean_up(const Layout& layout) {
    std::error_code ec;
    // The journal first: without it the rest is only rubbish, never a half-done update.
    fs::remove(layout.work_dir() / "journal", ec);
    for (const char* name : {"journal.tmp", "package", "package.borealis-resume.json", "new", "old", "lock"}) {
        fs::remove_all(layout.work_dir() / name, ec);
    }
    fs::remove(layout.work_dir(), ec); // only when empty
}

bool Lock::try_acquire(const Layout& layout) {
    if (held()) {
        return true;
    }
    std::error_code ec;
    if (!fs::is_directory(layout.work_dir(), ec)) {
        return false;
    }
    const fs::path file = layout.work_dir() / "lock";
#if defined(_WIN32)
    // No sharing: a second open fails until this handle is closed.
    const HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    mHandle = reinterpret_cast<intptr_t>(h);
#else
    const int fd = open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) {
        return false;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return false;
    }
    mHandle = fd;
#endif
    return true;
}

void Lock::release() {
    if (!held()) {
        return;
    }
#if defined(_WIN32)
    CloseHandle(reinterpret_cast<HANDLE>(mHandle));
#else
    close(static_cast<int>(mHandle));
#endif
    mHandle = kNone;
}

#if defined(_WIN32)

TrialResult run_trial(const Layout& layout, const fs::path& program, const std::vector<std::string>& arguments) {
    TrialResult result;
    std::wstring commandLine = process_args::command_line(program.wstring(), arguments);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
            &process))
    {
        result.error = "it could not be started (error " + std::to_string(GetLastError()) + ")";
        return result;
    }
    CloseHandle(process.hThread);
    result.started = true;
    for (;;) {
        const bool ended = WaitForSingleObject(process.hProcess, 250) == WAIT_OBJECT_0;
        result.confirmed = load_journal(layout).stage == Stage::Confirmed;
        if (ended) {
            DWORD code = 1;
            GetExitCodeProcess(process.hProcess, &code);
            result.ended     = true;
            result.exitCode  = static_cast<int>(code);
            result.confirmed = result.confirmed || code == 0;
        }
        if (result.ended || result.confirmed) {
            break;
        }
    }
    CloseHandle(process.hProcess);
    return result;
}

#else

namespace {
volatile sig_atomic_t sChild = 0;
void forward_signal(int signal) {
    if (sChild > 0) {
        kill(static_cast<pid_t>(sChild), signal);
    }
}
} // namespace

TrialResult run_trial(const Layout& layout, const fs::path& program, const std::vector<std::string>& arguments) {
    TrialResult result;
    std::vector<std::string> storage{program.string()};
    storage.insert(storage.end(), arguments.begin(), arguments.end());
    std::vector<char*> argv;
    for (std::string& s : storage) {
        argv.push_back(s.data());
    }
    argv.push_back(nullptr);
    pid_t pid = 0;
    std::fflush(nullptr);
    if (const int code = posix_spawn(&pid, program.c_str(), nullptr, nullptr, argv.data(), environ); code != 0) {
        result.error = std::string("it could not be started (") + std::strerror(code) + ")";
        return result;
    }
    result.started = true;
    // A request to stop this process is meant for the game. Ctrl+C reaches both by itself.
    sChild = pid;
    struct sigaction forward{};
    struct sigaction oldTerm{};
    struct sigaction oldHup{};
    struct sigaction oldInt{};
    struct sigaction ignore{};
    forward.sa_handler = forward_signal;
    ignore.sa_handler  = SIG_IGN;
    sigaction(SIGTERM, &forward, &oldTerm);
    sigaction(SIGHUP, &forward, &oldHup);
    sigaction(SIGINT, &ignore, &oldInt);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    sChild = 0;
    sigaction(SIGTERM, &oldTerm, nullptr);
    sigaction(SIGHUP, &oldHup, nullptr);
    sigaction(SIGINT, &oldInt, nullptr);
    result.ended = true;
    // Stopped by the player (Ctrl+C, a session ending) says nothing about the new version.
    const bool stopped = WIFSIGNALED(status) && (WTERMSIG(status) == SIGINT || WTERMSIG(status) == SIGTERM ||
                                                    WTERMSIG(status) == SIGHUP);
    result.exitCode  = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    result.confirmed = load_journal(layout).stage == Stage::Confirmed || stopped ||
                       (WIFEXITED(status) && WEXITSTATUS(status) == 0);
    return result;
}

#endif

} // namespace mppm::launcher::update_core
