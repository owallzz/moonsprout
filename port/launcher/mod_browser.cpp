#include "mod_browser.hpp"

#include "branding.hpp"
#include "mod_package.hpp"
#include "mppm/launcher.hpp"
#include "p2_mods.hpp"
#include "p2_online.hpp"
#include "settings.hpp"
#include "ui/ui.hpp"
#include "update_check.hpp"

#include "../mods/pure/modset.hpp"

#include <borealis/http.hpp>
#include <borealis/io.hpp>
#include <borealis/task.hpp>
#include <fmt/format.h>

#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>

namespace mppm::launcher::mod_browser {
namespace {

namespace fs = std::filesystem;
namespace http = borealis::http;
namespace pure = mods::pure;

struct ListResult {
    pure::ModIndex index;
    std::vector<mods::ModInfo> installed;
};

ListState sState = ListState::Idle;
pure::ModIndex sList;
std::string sListSource; // where sList came from
std::string sListError;
std::vector<mods::ModInfo> sInstalled;
std::vector<pure::ModUpdate> sUpdates;
unsigned sGeneration = 0;
unsigned sInstalls   = 0;

std::string sFetchSource;
borealis::Task<http::Result> sFetch;
borealis::Task<ListResult> sRead;                         // parses the list and reads the folder
borealis::Task<std::vector<mods::ModInfo>> sLocalScan;    // reads the folder alone
bool sCheckStarted = false;
bool sCheckWaits   = false; // the automatic check first looks whether any mod is installed
bool sNotify       = false; // tell the player about updates when the list arrives

Status sStatus;
pure::IndexMod sWant;
borealis::Task<http::Result> sDownload;
borealis::Task<mod_package::Result> sInstall;
bool sTooLarge = false;
bool sCancel   = false; // the player pressed Cancel; kept between the steps
bool sPrepared = false; // unpacked and checked; waits for its swap
bool sCleaned  = false; // leftovers of an earlier run are gone
std::chrono::steady_clock::time_point sSwapUntil;

bool is_file(const std::string& source) {
    return source.find("://") == std::string::npos;
}

template <typename T>
std::optional<T> take(borealis::Task<T>& task) {
    std::optional<T> result;
    try {
        result = task.try_take();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "mppm: mod browser: %s\n", e.what());
    }
    task = {};
    return result;
}

void find_updates() {
    sUpdates = pure::find_updates(sInstalled, sList);
    // An author's linked folder is never replaced, so there is nothing to offer.
    std::erase_if(sUpdates, [dir = mods::scan_args().dir](const pure::ModUpdate& u) { return mod_package::linked(dir, u.id); });
    ++sGeneration;
}

void list_failed(std::string message) {
    std::fprintf(stderr, "mppm: mod list: %s\n", message.c_str());
    sListError = std::move(message);
    sState     = ListState::Failed;
    sNotify    = false;
    if (sListSource != sFetchSource) { // another list's mods must not stay on screen
        sList = {};
        sUpdates.clear();
    }
    ++sGeneration;
}

std::string http_error(const http::Result& r) {
    switch (r.error) {
    case http::Error::None:
        return fmt::format("The server answered HTTP {}.", r.response.statusCode);
    case http::Error::NoBackend:
        return "Downloads are not available on this system.";
    case http::Error::TooLarge:
        return "The mod list is too large.";
    case http::Error::Io:
        return "The download couldn't be written to disk.";
    case http::Error::InvalidUrl:
    case http::Error::UnsupportedScheme:
        return "The address isn't valid.";
    default:
        return "The server couldn't be reached. Check your internet connection.";
    }
}

bool http_ok(const std::optional<http::Result>& r) {
    return r && r->error == http::Error::None && r->response.statusCode >= 200 && r->response.statusCode < 300;
}

void read_list(std::string body, bool local) {
    sRead = borealis::spawn([body = std::move(body), local, dir = mods::scan_args().dir](borealis::TaskContext&) {
        return ListResult{pure::parse_index(body, branding::kVersion, local), mod_package::installed(dir)};
    });
}

void notify_updates() {
    if (sUpdates.empty() || !launcher::prelaunch_open()) { // not over a game that started meanwhile
        return;
    }
    ui::push_toast({
        .type    = "info",
        .title   = sUpdates.size() == 1 ? "Mod update available" : "Mod updates available",
        .content = sUpdates.size() == 1
                       ? fmt::format("{} v{} is out. Open Mods to update.", ui::escape(sUpdates[0].name), ui::escape(sUpdates[0].to))
                       : fmt::format("{} of your mods have a new version. Open Mods to update.", sUpdates.size()),
        .duration = std::chrono::seconds(8),
    });
}

void poll_list() {
    if (sLocalScan && sLocalScan.ready()) {
        if (auto found = take(sLocalScan)) {
            sInstalled = std::move(*found);
            find_updates();
        }
        if (std::exchange(sCheckWaits, false) && !sInstalled.empty()) {
            sNotify = true;
            refresh();
        }
    }
    if (sFetch && sFetch.ready()) {
        auto r = take(sFetch);
        if (http_ok(r)) {
            read_list(std::move(r->response.body), false);
        } else {
            list_failed(r ? http_error(*r) : "The mod list couldn't be read.");
        }
    }
    if (sRead && sRead.ready()) {
        auto r = take(sRead);
        if (!r || !r->index.ok) {
            list_failed(r ? r->index.error : "The mod list couldn't be read.");
            return;
        }
        for (const std::string& why : r->index.skipped) {
            std::fprintf(stderr, "mppm: mod list: skipped %s\n", why.c_str());
        }
        sList       = std::move(r->index);
        sInstalled  = std::move(r->installed);
        sListSource = sFetchSource;
        sListError.clear();
        sState = ListState::Ready;
        find_updates();
        if (std::exchange(sNotify, false)) {
            notify_updates();
        }
    }
}

// `unchanged`: the installed mods are as they were, and the player is told so.
void install_failed(std::string message, bool unchanged = true) {
    std::fprintf(stderr, "mppm: mod install: %s: %s\n", sStatus.id.c_str(), message.c_str());
    sStatus.phase   = Phase::Failed;
    sStatus.message = std::move(message) + (unchanged ? " Your installed mods are unchanged." : "");
}

void remove_download() {
    std::error_code ec;
    const fs::path zip = mod_package::download_path(mods::scan_args().dir, sWant.id);
    fs::path resume    = zip;
    resume += ".borealis-resume.json";
    fs::remove(zip, ec);
    fs::remove(resume, ec);
    fs::remove(zip.parent_path(), ec); // when empty
}

void begin_install(fs::path localZip) {
    sStatus.phase = Phase::Installing;
    sInstall      = borealis::spawn([dir = mods::scan_args().dir, want = sWant, localZip = std::move(localZip)](borealis::TaskContext& ctx) {
        if (!localZip.empty()) {
            std::error_code ec;
            const fs::path zip = mod_package::download_path(dir, want.id);
            fs::create_directories(zip.parent_path(), ec);
            fs::copy_file(localZip, zip, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                return mod_package::Result{.error = "The mod's zip couldn't be copied: " + ec.message() + "."};
            }
        }
        return mod_package::prepare(dir, want, branding::kVersion, [&ctx] { return !ctx.cancel_requested(); });
    });
}

// On this thread, so that the renames can't overlap with the game reading its mods, a match, or the exit.
// A virus scanner may hold a new file for a moment: tried again every frame for two seconds.
void swap_in() {
    const fs::path dir       = mods::scan_args().dir;
    const std::string locked = locked_reason();
    if (sCancel || !locked.empty()) {
        sPrepared = false;
        mod_package::discard(dir);
        if (sCancel) {
            sStatus.phase = Phase::Canceled;
        } else {
            install_failed(locked);
        }
        return;
    }
    mod_package::Result result;
    const mod_package::Commit done = mod_package::commit(dir, sWant.id, result);
    if (done == mod_package::Commit::Busy && std::chrono::steady_clock::now() < sSwapUntil) {
        return;
    }
    sPrepared = false;
    if (done == mod_package::Commit::Done) {
        std::fprintf(stderr, "mppm: mod browser: installed %s %s\n", sWant.id.c_str(), sWant.version.c_str());
        sStatus.update = result.replaced;
        sStatus.phase  = Phase::Done;
        ++sInstalls;
        sLocalScan = borealis::spawn([dir](borealis::TaskContext&) { return mod_package::installed(dir); });
    } else if (done == mod_package::Commit::Busy) {
        mod_package::discard(dir);
        install_failed("A file of the mod is in use: " + result.error + ".");
    } else {
        install_failed(result.error, false);
    }
}

void poll_install() {
    if (sStatus.phase == Phase::Downloading && sDownload) {
        watch_download();
        sStatus.done = sDownload.progress().completed;
        if (!sDownload.ready()) {
            return;
        }
        const auto r = take(sDownload);
        const std::string locked = locked_reason();
        if (sCancel || !locked.empty()) { // a game or a match may have started since
            remove_download();
            if (sCancel) {
                sStatus.phase = Phase::Canceled;
            } else {
                install_failed(locked);
            }
        } else if (http_ok(r) && !sTooLarge) {
            fs::path resume = mod_package::download_path(mods::scan_args().dir, sWant.id);
            resume += ".borealis-resume.json";
            std::error_code ec;
            fs::remove(resume, ec);
            begin_install({});
        } else {
            remove_download();
            install_failed(sTooLarge ? "The download is larger than the mod list says, so it was stopped."
                           : r       ? http_error(*r)
                                     : "The download failed.");
        }
    } else if (sStatus.phase == Phase::Installing && sInstall && sInstall.ready()) {
        const auto r = take(sInstall);
        if (r && r->ok) {
            sPrepared  = true;
            sSwapUntil = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        } else if (r && r->canceled) {
            sStatus.phase = Phase::Canceled;
        } else {
            install_failed(r ? r->error : "The mod couldn't be installed.");
        }
    }
    if (sPrepared) {
        swap_in();
    }
}

bool busy() {
    return sStatus.phase == Phase::Downloading || sStatus.phase == Phase::Installing;
}

} // namespace

void refresh() {
    if (sState == ListState::Loading) {
        return;
    }
    sFetchSource = settings().mods.indexUrl.get();
    sState       = ListState::Loading;
    ++sGeneration;
    if (sFetchSource.empty()) {
        list_failed("No mod list is set. Settings, Interface, Mod List has its address.");
    } else if (is_file(sFetchSource)) {
        std::string body;
        if (pure::read_file(borealis::io::fs_path_from_utf8(sFetchSource), pure::kIndexMaxBytes, &body)) {
            read_list(std::move(body), true);
        } else {
            list_failed("The mod list file couldn't be read.");
        }
    } else if (!pure::is_https_url(sFetchSource)) {
        list_failed("The mod list's address must start with https://.");
    } else {
        sFetch = http::start({
            .url            = sFetchSource,
            .connectTimeout = std::chrono::milliseconds(15000),
            .idleTimeout    = std::chrono::milliseconds(15000),
            .totalTimeout   = std::chrono::milliseconds(60000),
            .maxBodyBytes   = pure::kIndexMaxBytes,
        });
    }
}

void begin_update_check() {
    // The same consent as the game's own check: the first-run answer and Check for Updates. Copies
    // another program keeps up to date never ask that question, so nothing is fetched there until
    // the player opens the browser.
    if (sCheckStarted || !settings().interface.presetChosen.get() || !settings().interface.checkForUpdates.get() ||
        !settings().mods.checkForUpdates.get() || update_check::managed()) {
        return;
    }
    sCheckStarted = true;
    const mods::ScanArgs args = mods::scan_args();
    if (args.off || args.dir.empty() || sState != ListState::Idle) {
        return;
    }
    sCheckWaits = true;
    sLocalScan  = borealis::spawn([dir = args.dir](borealis::TaskContext&) { return mod_package::installed(dir); });
}

void watch_download() {
    if (sStatus.phase == Phase::Downloading && sDownload && !sTooLarge && sDownload.progress().completed > sWant.size) {
        sTooLarge = true; // the server sends something else: don't fill the disk with it
        sDownload.cancel();
    }
}

void recover() {
    if (const mods::ScanArgs args = mods::scan_args(); !args.off) {
        mod_package::recover(args.dir);
    }
}

void frame() {
    poll_list();
    poll_install();
}

ListState list_state() { return sState; }
const pure::ModIndex& list() { return sList; }
const std::string& list_error() { return sListError; }
const std::vector<mods::ModInfo>& installed() { return sInstalled; }
const std::vector<pure::ModUpdate>& updates() { return sUpdates; }
unsigned generation() { return sGeneration; }
unsigned installs() { return sInstalls; }

std::string locked_reason() {
    if (!launcher::prelaunch_open()) {
        return "Return to the start menu to install mods.";
    }
    if (mods::scan_args().off) {
        return "Mods are off for this run (--no-mods).";
    }
    if (mppm::online::active()) { // the lobby already compares everyone's mods
        return "Leave the online session to install mods.";
    }
    return mods::locked_reason();
}

bool install(const std::string& id) {
    if (busy() || !locked_reason().empty()) {
        return false;
    }
    const pure::IndexMod* found = nullptr;
    for (const pure::IndexMod& mod : sList.mods) {
        if (mod.id == id) {
            found = &mod;
        }
    }
    if (found == nullptr || !found->compatible) {
        return false;
    }
    sWant     = *found;
    sTooLarge = false;
    sCancel   = false;
    sPrepared = false;
    sStatus   = {.phase = Phase::Downloading, .id = sWant.id, .name = sWant.name, .version = sWant.version, .total = sWant.size};
    for (const mods::ModInfo& mod : sInstalled) {
        sStatus.update = sStatus.update || mod.id == id;
    }
    std::string error;
    if (!mods::ensure_dir(&error)) {
        install_failed(error);
        return true;
    }
    const fs::path dir = mods::scan_args().dir;
    std::error_code ec;
    if (!std::exchange(sCleaned, true)) { // a run that was closed in the middle
        fs::remove_all(dir / ".download", ec);
        mod_package::discard(dir);
    }
    if (mod_package::linked(dir, id)) {
        install_failed("This mod's folder is a link to another folder. Update it there by hand.");
        return true;
    }
    if (const auto space = fs::space(dir, ec); !ec && space.available < sWant.size + (uint64_t{32} << 20)) {
        install_failed("There is not enough free disk space for the download.");
        return true;
    }
    if (sWant.download.find("://") == std::string::npos) { // only a list on this computer has these
        begin_install(borealis::io::fs_path_from_utf8(sListSource).parent_path() / borealis::io::fs_path_from_utf8(sWant.download));
        return true;
    }
    remove_download(); // what an earlier run left
    const fs::path zip = mod_package::download_path(dir, sWant.id);
    fs::create_directories(zip.parent_path(), ec);
    sDownload = http::start({
        .url            = sWant.download,
        .downloadTo     = zip,
        .connectTimeout = std::chrono::milliseconds(15000),
        .idleTimeout    = std::chrono::milliseconds(30000),
    });
    return true;
}

void cancel() {
    sCancel = busy();
    if (sStatus.phase == Phase::Downloading) {
        sDownload.cancel();
    } else if (sStatus.phase == Phase::Installing && sInstall) {
        sInstall.cancel();
    }
}

const Status& status() { return sStatus; }

void reset() {
    if (!busy()) {
        sStatus = {};
    }
}

} // namespace mppm::launcher::mod_browser
