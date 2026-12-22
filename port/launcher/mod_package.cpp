#include "mod_package.hpp"

#include "../mods/pure/load_order.hpp"
#include "../mods/pure/manifest.hpp"
#include "../mods/pure/modset.hpp"
#include "../mods/pure/paths.hpp"
#include "../mods/pure/sha256.hpp"
#include "zip_extract.hpp"

#include <borealis/io.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <fstream>
#include <map>
#include <set>
#include <system_error>
#include <thread>
#include <vector>

namespace mppm::launcher::mod_package {
namespace {

namespace fs = std::filesystem;
namespace pure = mods::pure;

constexpr size_t kMaxZipEntries = 20000;
constexpr const char* kLinked = "This mod's folder is a link to another folder. Update it there by hand.";

bool present(const fs::path& path) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}

bool is_link(const fs::path& path) {
    std::error_code ec;
    const fs::file_type type = fs::symlink_status(path, ec).type();
#if defined(_MSC_VER)
    if (type == fs::file_type::junction) {
        return true;
    }
#endif
    return type == fs::file_type::symlink;
}

// A mod that is installed anew stays off, also when load_order.txt still lists it from an earlier time.
bool switch_off(const fs::path& modsDir, const std::string& id) {
    std::string text;
    if (!pure::read_file(modsDir / "load_order.txt", pure::kLoadOrderMaxBytes, &text)) {
        return true; // no such file: nothing is on
    }
    pure::LoadOrder order = pure::parse_load_order(text);
    bool changed = false;
    for (mods::OrderEntry& entry : order.entries) {
        if (entry.id == id && entry.enabled) {
            entry.enabled = false;
            changed       = true;
        }
    }
    if (!changed) {
        return true;
    }
    const fs::path temp = modsDir / "load_order.txt.tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << pure::format_load_order(order.entries);
        out.close();
        if (!out) {
            return false;
        }
    }
    std::string error;
    return borealis::io::atomic_replace(temp, modsDir / "load_order.txt", error);
}

bool same_file(const fs::path& zip, const pure::IndexMod& want, const std::function<bool()>& keepGoing) {
    std::error_code ec;
    if (fs::file_size(zip, ec) != want.size || ec) {
        return false;
    }
    std::ifstream in(zip, std::ios::binary);
    pure::Sha256 sha;
    std::vector<char> buf(size_t{1} << 18);
    while (in && keepGoing()) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        sha.update(buf.data(), static_cast<size_t>(in.gcount()));
    }
    return in.eof() && sha.finish() == want.sha256;
}

// The first error the mod checks found, or "".
std::string first_error(const std::vector<mods::Issue>& issues) {
    for (const auto& issue : issues) {
        if (issue.severity == mods::Severity::Error) {
            return issue.path.empty() ? issue.message : issue.path + ": " + issue.message;
        }
    }
    return {};
}

// Unpacks the zip into `stage` (a folder named after the id). The mod is at the zip's top or in one
// folder; other files (a readme, a licence) are left out.
std::string unpack(const fs::path& zip, const fs::path& stage, const pure::IndexMod& want, std::string_view buildVersion,
    const std::function<bool()>& keepGoing) {
    std::string error;
    std::vector<zip::Entry> entries;
    if (!zip::list(zip, entries, error, kMaxZipEntries)) {
        return "The mod's zip can't be read: " + error + ".";
    }
    std::map<std::string, const zip::Entry*> byName;
    std::string prefix;
    int manifests = 0;
    for (const auto& e : entries) {
        if (e.directory) {
            continue;
        }
        if (!byName.emplace(e.name, &e).second) {
            return "The mod's zip lists a file twice.";
        }
        const size_t slash = e.name.find('/');
        if (e.name == "mod.json" || (slash != std::string::npos && e.name.substr(slash) == "/mod.json")) {
            prefix = e.name.substr(0, e.name.size() - 8);
            ++manifests;
        }
    }
    if (manifests != 1) {
        return manifests == 0 ? "The mod's zip has no mod.json at the top." : "The mod's zip has more than one mod in it.";
    }
    const auto progress = [&](uint64_t) { return keepGoing(); };
    const zip::Entry& manifestEntry = *byName.at(prefix + "mod.json");
    std::string text;
    if (manifestEntry.size > pure::kManifestMaxBytes) {
        return "The mod's mod.json is too large.";
    }
    if (!zip::extract(zip, manifestEntry, stage / "mod.json", 0, progress, error) ||
        !pure::read_file(stage / "mod.json", pure::kManifestMaxBytes, &text)) {
        return "The mod's mod.json can't be read: " + error + ".";
    }
    const pure::Manifest manifest = pure::parse_manifest(text, want.id, buildVersion);
    if (const std::string problem = first_error(manifest.issues); !problem.empty()) {
        return "The mod has a problem: " + problem;
    }
    if (manifest.version != want.version) {
        return "The mod's zip has version " + manifest.version + ", but the list says " + want.version + ".";
    }
    uint64_t total = 0;
    std::set<std::string> keys;
    std::vector<const zip::Entry*> files;
    for (const std::string& name : manifest.files) {
        const pure::EntryKey key = pure::entry_key(name);
        if (!key.ok) {
            return "The mod has a problem: " + pure::clip_text(name, 240) + ": " + key.error;
        }
        const auto it = byName.find(prefix + name);
        if (it == byName.end()) {
            return "The mod's zip has no file " + name + ".";
        }
        if (!keys.insert(key.key).second) {
            return "The mod lists " + name + " twice.";
        }
        const uint64_t size = it->second->size;
        if (size > (key.archive ? pure::kMaxInnerFileBytes : pure::kMaxFileBytes) || (total += size) > pure::kMaxModBytes) {
            return "The mod is too large.";
        }
        files.push_back(it->second);
    }
    std::error_code ec;
    if (const auto space = fs::space(stage, ec); !ec && space.available < total + (uint64_t{32} << 20)) {
        return "There is not enough free disk space for the mod.";
    }
    for (size_t i = 0; i < files.size(); ++i) {
        if (!zip::extract(zip, *files[i], stage / fs::path(manifest.files[i]), 0, progress, error)) {
            return "The mod couldn't be unpacked: " + error + ".";
        }
    }
    return {};
}

} // namespace

fs::path download_path(const fs::path& modsDir, const std::string& id) {
    return modsDir / ".download" / (id + ".zip");
}

std::vector<mods::ModInfo> installed(const fs::path& modsDir) {
    std::vector<mods::ModInfo> found;
    std::error_code ec;
    for (fs::directory_iterator it(modsDir, ec), end; !ec && it != end && found.size() < pure::kMaxModFolders; it.increment(ec)) {
        std::error_code typeError;
        const std::string id = borealis::io::fs_path_to_string(it->path().filename());
        std::string text;
        if (!pure::valid_id(id) || !it->is_directory(typeError) ||
            !pure::read_file(it->path() / "mod.json", pure::kManifestMaxBytes, &text)) {
            continue;
        }
        const pure::Manifest manifest = pure::parse_manifest(text, id, "");
        mods::ModInfo mod;
        mod.id      = id;
        mod.name    = manifest.name;
        mod.version = manifest.version;
        mod.dir     = it->path();
        found.push_back(std::move(mod));
    }
    return found;
}

bool linked(const fs::path& modsDir, const std::string& id) {
    return is_link(modsDir / id);
}

void discard(const fs::path& modsDir) {
    std::error_code ec;
    fs::remove_all(modsDir / ".staging", ec);
}

Result prepare(const fs::path& modsDir, const pure::IndexMod& want, std::string_view buildVersion,
    const std::function<bool()>& keepGoing) {
    Result result;
    std::error_code ec;
    const fs::path zip     = download_path(modsDir, want.id);
    const fs::path staging = modsDir / ".staging";
    const fs::path stage   = staging / want.id;
    const auto finish = [&](std::string error) {
        if (!error.empty()) {
            discard(modsDir);
        }
        fs::remove(zip, ec);
        fs::remove(zip.parent_path(), ec); // when empty
        result.canceled = !keepGoing() && !error.empty();
        result.error    = std::move(error);
        result.ok       = result.error.empty();
        return result;
    };
    // The parser checked the id; it is a path from here on, so be certain.
    if (!pure::valid_id(want.id)) {
        return finish("The mod's id is not allowed.");
    }
    if (linked(modsDir, want.id)) {
        return finish(kLinked);
    }
    try {
        if (!same_file(zip, want, keepGoing)) {
            return finish("The download doesn't match the mod list's checksum, so it was deleted.");
        }
        fs::remove_all(staging, ec);
        fs::create_directories(stage, ec);
        if (ec) {
            return finish("The mods folder can't be written to: " + ec.message() + ".");
        }
        if (std::string error = unpack(zip, stage, want, buildVersion, keepGoing); !error.empty()) {
            return finish(std::move(error));
        }
        // The checks every mod gets when the folder is read, before it takes the old one's place.
        const pure::FullScan scan = pure::scan_dir(staging, buildVersion, {});
        if (scan.scan.mods.size() != 1 || !scan.scan.mods[0].valid) {
            const std::string problem = scan.scan.mods.empty() ? std::string() : first_error(scan.scan.mods[0].issues);
            return finish("The mod has a problem: " + (problem.empty() ? std::string("it can't be read.") : problem));
        }
    } catch (const std::exception& e) { // out of memory, a path the system can't express
        return finish(std::string("The mod couldn't be unpacked: ") + e.what() + ".");
    }
    return finish(keepGoing() ? std::string() : std::string("Canceled."));
}

Commit commit(const fs::path& modsDir, const std::string& id, Result& result) {
    const fs::path staging  = modsDir / ".staging";
    const fs::path stage    = staging / id;
    const fs::path swap     = staging / ".swap";
    const fs::path older    = staging / ".older";
    const fs::path target   = modsDir / id;
    const fs::path previous = modsDir / ".previous" / id;
    std::error_code ec;
    result = {};
    if (!pure::valid_id(id) || !present(stage) || is_link(target)) {
        result.error = is_link(target) ? kLinked : "The unpacked mod is gone.";
        discard(modsDir);
        return Commit::Failed;
    }
    const auto busy = [&](const std::error_code& why) {
        result.error = why.message();
        std::error_code ignored;
        fs::remove(swap, ignored);
        return Commit::Busy;
    };
    result.replaced = present(target);
    if (!result.replaced) {
        if (!switch_off(modsDir, id)) {
            result.error = "load_order.txt couldn't be written.";
            return Commit::Busy;
        }
        fs::rename(stage, target, ec);
        if (ec) {
            return busy(ec);
        }
    } else {
        if (std::ofstream marker(swap, std::ios::binary); !(marker << id).flush()) {
            return busy(std::make_error_code(std::errc::io_error));
        }
        fs::create_directories(previous.parent_path(), ec);
        const bool hadOlder = present(previous);
        if (hadOlder) {
            fs::rename(previous, older, ec);
        }
        if (ec) {
            return busy(ec);
        }
        const auto older_back = [&] {
            std::error_code ignored;
            if (hadOlder) {
                fs::rename(older, previous, ignored);
            }
        };
        fs::rename(target, previous, ec);
        if (ec) {
            older_back();
            return busy(ec);
        }
        fs::rename(stage, target, ec);
        if (ec) {
            std::error_code back;
            fs::rename(previous, target, back);
            if (back) {
                // The marker stays: the next start tries again.
                result.error = "The mod couldn't be installed (" + ec.message() +
                               "). The old version is in .previous in the mods folder and goes back at the next start.";
                return Commit::Failed;
            }
            older_back();
            return busy(ec);
        }
    }
    fs::remove(swap, ec);
    discard(modsDir);
    result.error.clear();
    result.ok = true;
    return Commit::Done;
}

void recover(const fs::path& modsDir) {
    const fs::path staging = modsDir / ".staging";
    std::string id;
    if (modsDir.empty() || !pure::read_file(staging / ".swap", 256, &id)) {
        return; // no swap was running
    }
    std::error_code ec;
    if (pure::valid_id(id)) {
        const fs::path target   = modsDir / id;
        const fs::path previous = modsDir / ".previous" / id;
        if (!present(target) && present(previous)) {
            fs::rename(previous, target, ec);
            std::fprintf(stderr, "mppm: mods: %s: an update was interrupted; the old version is %s\n", id.c_str(),
                ec ? "still in .previous" : "back");
            if (ec) {
                return; // tried again at the next start
            }
        }
        if (!present(previous) && present(staging / ".older")) {
            fs::rename(staging / ".older", previous, ec);
        }
    }
    discard(modsDir);
}

Result install(const fs::path& modsDir, const pure::IndexMod& want, std::string_view buildVersion,
    const std::function<bool()>& keepGoing) {
    Result result = prepare(modsDir, want, buildVersion, keepGoing);
    if (!result.ok) {
        return result;
    }
    for (int i = 0;; ++i) {
        const Commit done = commit(modsDir, want.id, result);
        if (done != Commit::Busy) {
            return result;
        }
        if (i == 20) {
            discard(modsDir);
            return result;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

} // namespace mppm::launcher::mod_package
