#include "mod_package.hpp"

#include "../mods/pure/manifest.hpp"
#include "../mods/pure/modset.hpp"
#include "../mods/pure/paths.hpp"
#include "../mods/pure/sha256.hpp"
#include "zip_extract.hpp"

#include <borealis/io.hpp>

#include <algorithm>
#include <chrono>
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

// A virus scanner may hold a new file for a moment.
bool move_folder(const fs::path& from, const fs::path& to, std::string& error) {
    for (int i = 0;; ++i) {
        std::error_code ec;
        fs::rename(from, to, ec);
        if (!ec) {
            return true;
        }
        if (i == 20) {
            error = ec.message();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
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
    if (!zip::list(zip, entries, error)) {
        return "The mod's zip can't be read: " + error + ".";
    }
    if (entries.size() > kMaxZipEntries) {
        return "The mod's zip has too many files.";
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

Result install(const fs::path& modsDir, const pure::IndexMod& want, std::string_view buildVersion,
    const std::function<bool()>& keepGoing) {
    Result result;
    std::error_code ec;
    const fs::path zip     = download_path(modsDir, want.id);
    const fs::path staging = modsDir / ".staging";
    const fs::path stage   = staging / want.id;
    const auto finish = [&](std::string error) {
        fs::remove_all(staging, ec);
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
    const fs::path target = modsDir / want.id;
    if (is_link(target)) {
        return finish("This mod's folder is a link to another folder. Update it there by hand.");
    }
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
    if (!keepGoing()) {
        return finish("Canceled.");
    }
    std::string error;
    const fs::path previous = modsDir / ".previous" / want.id;
    const bool replaces = present(target);
    if (replaces) {
        fs::remove_all(previous, ec);
        fs::create_directories(previous.parent_path(), ec);
        if (!move_folder(target, previous, error)) {
            return finish("The installed version couldn't be moved: " + error + ".");
        }
    }
    if (!move_folder(stage, target, error)) {
        std::string back;
        if (replaces && !move_folder(previous, target, back)) {
            return finish("The mod couldn't be installed (" + error + "). The old version is in .previous in the mods folder.");
        }
        return finish("The mod couldn't be installed: " + error + ".");
    }
    fs::remove_all(staging, ec);
    fs::remove(zip, ec);
    fs::remove(zip.parent_path(), ec);
    result.ok = true;
    return result;
}

} // namespace mppm::launcher::mod_package
