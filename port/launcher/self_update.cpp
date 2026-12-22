#include "self_update.hpp"

#include "branding.hpp"
#include "mppm/launcher.hpp"
#include "process_args.hpp"
#include "restart.hpp"
#include "settings.hpp"
#include "ui/ui.hpp"
#include "update_check.hpp"
#include "update_core.hpp"

#include <borealis/http.hpp>
#include <borealis/io.hpp>
#include <borealis/task.hpp>
#include <fmt/format.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iterator>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace mppm::launcher::self_update {
namespace {

namespace core = update_core;
namespace fs = std::filesystem;

constexpr uint64_t kMaxDownload = uint64_t{512} << 20; // releases are about 30 MB
constexpr uint64_t kNeededSpace = uint64_t{400} << 20; // the download, its unpacked copy and room to spare
constexpr int kRenameRetryMs = 10000;
constexpr auto kConfirmAfter = std::chrono::seconds(3);
constexpr int kConfirmFrames = 60;

const char* env(const char* name) {
    const char* v = std::getenv(name);
    return v != nullptr && v[0] != '\0' ? v : nullptr;
}

fs::path executable() {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return n > 0 && n < std::size(buf) ? fs::path(std::wstring(buf, n)) : fs::path();
#elif defined(__linux__) && !defined(__ANDROID__)
    std::error_code ec;
    const fs::path path = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path() : path;
#else
    return {}; // macOS and Android only tell the player about a new version
#endif
}

const core::Layout& layout() {
    static const core::Layout sLayout = [] {
        const char* appImage = env("APPIMAGE");
        const char* appDir   = env("APPDIR");
        const fs::path exe   = executable();
        return exe.empty() ? core::Layout{} : core::detect_layout(exe, appImage != nullptr ? appImage : "", appDir != nullptr ? appDir : "");
    }();
    return sLayout;
}

bool sUpdatedAtStart = false; // an update was installed or undone on the way here (the test hook stops then)
bool sTrial = false; // this process is a freshly installed version that has not been confirmed
std::string sTrialVersion;
std::string sFailure;
core::Lock sLock;

struct Prepared {
    bool ok = false;
    bool canceled = false;
    std::string error;
};

struct Install {
    Status status;
    core::Sha256 digest{};
    borealis::Task<borealis::http::Result> download;
    borealis::Task<Prepared> prepare;
    bool tooLarge = false;
};
Install sInstall;

void fail(std::string message) {
    std::fprintf(stderr, "mppm: update: %s\n", message.c_str());
    sInstall.status.phase   = Phase::Failed;
    sInstall.status.message = std::move(message);
    sLock.release();
}

[[noreturn]] void leave(int code) {
    std::fflush(nullptr);
    std::_Exit(code);
}

void log(const std::string& text) { std::fprintf(stderr, "mppm: update: %s\n", text.c_str()); }

// The files could not be put back. Everything is still on the disk: say where, and stop before a
// half-replaced copy runs. The next start tries again.
[[noreturn]] void give_up(const std::string& error) {
    const std::string text = fmt::format("The update of {} could not be undone ({}). Close other programs that use its "
                                         "folder and start it again. The old version's files are in {}.",
        branding::kProductName, error, borealis::io::fs_path_to_string(layout().work_dir() / "old"));
    log(text);
#if defined(_WIN32)
    if (env("MPPM_UPDATE_TEST") == nullptr) {
        const std::wstring wide = borealis::io::fs_path_from_utf8(text).wstring();
        MessageBoxW(nullptr, wide.c_str(), L"Moonsprout", MB_OK | MB_ICONERROR);
    }
#endif
    leave(1);
}

// This process is the new version, and the old one has just been put back: start that and leave.
[[noreturn]] void start_program_and_leave() {
    const fs::path program = layout().program_path();
    const std::vector<std::string> args = process_args::original();
    sLock.release();
#if defined(_WIN32)
    std::wstring line = process_args::command_line(program.wstring(), args);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL ok = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process);
    leave(ok ? 0 : 1);
#elif defined(__linux__)
    std::vector<std::string> storage{program.string()};
    storage.insert(storage.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (std::string& s : storage) {
        argv.push_back(s.data());
    }
    argv.push_back(nullptr);
    std::fflush(nullptr);
    execv(program.c_str(), argv.data());
    leave(1);
#else
    leave(1);
#endif
}

void finish_failed(const std::string& message) {
    log("undone: " + message);
    sFailure = message;
    sLock.release();
    core::clean_up(layout());
}

// Swaps the prepared files in, starts the new version and watches it. Returns only when the old
// version is back and this process is it.
void install_ready(core::Journal journal) {
    std::string error;
    log(fmt::format("installing {} over {}", journal.to, journal.from));
    if (!core::apply(layout(), journal, kRenameRetryMs, error)) {
        if (journal.stage == core::Stage::Swapping || journal.stage == core::Stage::Trial) {
            give_up(error);
        }
        finish_failed(error);
        return;
    }
    // The lock stays with this process during the trial: another copy started meanwhile leaves the
    // files alone, and if this process dies the new version sees that nobody watches it.
    const core::TrialResult trial = core::run_trial(layout(), layout().program_path(), process_args::original());
    if (trial.confirmed) {
        if (core::load_journal(layout()).stage != core::Stage::Confirmed) {
            journal.stage = core::Stage::Confirmed;
            core::save_journal(layout(), journal, error);
        }
        log(fmt::format("{} is running", journal.to));
        sLock.release();
#if !defined(_WIN32)
        core::clean_up(layout()); // on Windows this program still runs from old/: the next start does it
#endif
        leave(trial.ended ? trial.exitCode : 0);
    }
    const std::string reason = trial.started
                                   ? fmt::format("v{} stopped while it was starting (code {}).", journal.to, trial.exitCode)
                                   : fmt::format("v{} did not start: {}.", journal.to, trial.error);
    if (!core::roll_back(layout(), journal, reason, kRenameRetryMs, error)) {
        give_up(error);
    }
    finish_failed(reason);
}

#if defined(_WIN32)
// "Installed apps" shows the version the installer wrote. Only for the copy the installer made.
void update_uninstall_entry(const std::string& version) {
    constexpr const wchar_t* kKey =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{C1C82A41-4090-4DD1-B1D9-F80B710382E3}_is1";
    for (const HKEY hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(hive, kKey, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &key) != ERROR_SUCCESS) {
            continue;
        }
        wchar_t location[MAX_PATH * 4] = {};
        DWORD size = sizeof(location) - sizeof(wchar_t);
        std::error_code ec;
        if (RegQueryValueExW(key, L"InstallLocation", nullptr, nullptr, reinterpret_cast<BYTE*>(location), &size) == ERROR_SUCCESS &&
            fs::equivalent(fs::path(location), layout().root, ec) && !ec)
        {
            const auto set = [&](const wchar_t* name, const std::string& utf8) {
                const std::wstring value = borealis::io::fs_path_from_utf8(utf8).wstring();
                RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                    static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
            };
            set(L"DisplayVersion", version);
            set(L"DisplayName", fmt::format("{} {}", branding::kProductName, version));
        }
        RegCloseKey(key);
    }
}
#endif

Prepared prepare(const core::Layout& where, const core::Sha256& want, core::Journal journal, borealis::TaskContext& ctx) {
    Prepared result;
    const auto keepGoing = [&] { return !ctx.cancel_requested(); };
    const auto stop = [&](std::string error) {
        result.canceled = ctx.cancel_requested();
        result.error    = std::move(error);
        std::error_code ec;
        fs::remove_all(where.work_dir() / "new", ec);
        return result;
    };
    std::string error;
    core::Sha256 have{};
    if (!core::hash_file(where.work_dir() / "package", have, keepGoing, error)) {
        return stop(error);
    }
    if (have != want) {
        std::error_code ec;
        fs::remove(where.work_dir() / "package", ec); // damaged or replaced: never resumed or reused
        return stop("the download does not match the release's checksum, so it was deleted");
    }
    if (!core::unpack(where, journal.items, keepGoing, error)) {
        return stop(error);
    }
    std::error_code ec;
    fs::remove(where.work_dir() / "package", ec);
    if (ctx.cancel_requested()) {
        return stop("canceled");
    }
    journal.stage = core::Stage::Ready;
    if (!core::save_journal(where, journal, error)) {
        return stop(error);
    }
    result.ok = true;
    return result;
}

void start_prepare() {
    sInstall.status.phase = Phase::Preparing;
    core::Journal journal;
    journal.from = branding::kVersion;
    journal.to   = sInstall.status.version;
    sInstall.prepare = borealis::spawn([where = layout(), want = sInstall.digest, journal](borealis::TaskContext& ctx) {
        return prepare(where, want, journal, ctx);
    });
}

std::string download_failure(const borealis::http::Result& r) {
    using borealis::http::Error;
    switch (r.error) {
    case Error::None:
        return fmt::format("The download server answered HTTP {}. Try again later.", r.response.statusCode);
    case Error::Timeout:
        return "The download timed out. Check your connection and try again.";
    case Error::Io:
        return "The download could not be written to disk (" + r.message + ").";
    default:
        return "The download failed: " + (r.message.empty() ? std::string("network error") : r.message) + ".";
    }
}

} // namespace

void on_process_start() {
    using update_check::Manager;
    const Manager manager = update_check::manager();
    if (manager == Manager::Package || update_check::in_flatpak() || layout().package == core::Package::None) {
        return;
    }
    std::error_code ec;
    if (!fs::is_directory(layout().work_dir(), ec)) {
        return;
    }
    std::string error;
    core::Journal journal = core::load_journal(layout(), &error);
    sUpdatedAtStart = journal.stage != core::Stage::None;
    bool locked = sLock.try_acquire(layout());
    // Another process is replacing the files right now, or may be about to: don't run on half of them. When
    // it only has an update ready, this start goes on after a moment.
    bool waited = false;
    for (int ms = 0; !locked && ((journal.stage == core::Stage::Swapping && ms < 60000) ||
                                    (journal.stage == core::Stage::Ready && ms < 1500)); ms += 100) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        locked  = sLock.try_acquire(layout());
        journal = core::load_journal(layout());
        waited  = waited || journal.stage == core::Stage::Swapping || journal.stage == core::Stage::Trial;
    }
    if (locked) {
        error.clear();
        journal = core::load_journal(layout(), &error); // it may have changed before the lock was taken
    } else if (journal.stage == core::Stage::Swapping) {
        log("another process is still installing the update");
        leave(1);
    } else if (waited) {
        start_program_and_leave(); // the files under this process are new now
    }
    if (!locked) {
        // Another process is downloading, or watches this one come up.
        if (journal.stage == core::Stage::Trial) {
            sTrial        = true;
            sTrialVersion = journal.to;
        }
        return;
    }
    if (!error.empty()) {
        log(error);
        journal = core::journal_from_old(layout()); // old files that were moved away go back
    }
    if (manager != Manager::None && journal.stage != core::Stage::Swapping && journal.stage != core::Stage::RolledBack) {
        sLock.release(); // RecompLauncher installs; only a half-replaced copy is still put right here
        return;
    }
    switch (journal.stage) {
    case core::Stage::Ready:
        if (journal.from == branding::kVersion) {
            install_ready(std::move(journal));
            return;
        }
        log("dropped a prepared update: this copy was replaced since");
        break;
    case core::Stage::Trial:
        if (journal.to == branding::kVersion || journal.from != branding::kVersion) {
            if (++journal.starts < 2) {
                core::save_journal(layout(), journal, error);
                sTrial        = true;
                sTrialVersion = journal.to;
                sLock.release();
                return;
            }
            if (!core::roll_back(layout(), journal, fmt::format("v{} did not start properly.", journal.to), kRenameRetryMs, error)) {
                give_up(error);
            }
            start_program_and_leave();
        }
        log("dropped an installed update: the old version was put back by hand");
        break;
    case core::Stage::Swapping:
        if (!core::roll_back(layout(), journal, "The update was interrupted.", kRenameRetryMs, error)) {
            give_up(error);
        }
        start_program_and_leave();
    case core::Stage::RolledBack:
        finish_failed(journal.message);
        return;
    case core::Stage::Confirmed:
    case core::Stage::None:
        break;
    }
    sLock.release();
    core::clean_up(layout());
}

Availability availability() {
    const std::string name = branding::kProductName;
    if (update_check::managed()) {
        return {false, update_check::summary()};
    }
    if (update_check::in_flatpak()) {
        return {false, core::flatpak_steps(update_check::latest_version())};
    }
    if (layout().package == core::Package::None) {
#if defined(__APPLE__) || defined(__ANDROID__)
        return {false, fmt::format("{} can't install updates itself on this system yet.", name)};
#else
        return {false, fmt::format("This isn't a released copy of {}, so it can't replace itself.", name)};
#endif
    }
    if (!core::is_release_version(branding::kVersion) && env("MPPM_UPDATE_PACKAGE") == nullptr) {
        return {false, "This is a development build, so it can't replace itself."};
    }
    std::string error;
    if (!sLock.held() && !core::can_write(layout(), error)) {
        return {false, fmt::format("{} can't update itself: {}.", name, error)};
    }
    return {true, {}};
}

void begin() {
    const Phase phase = sInstall.status.phase;
    if (phase == Phase::Downloading || phase == Phase::Preparing || phase == Phase::Ready) {
        return;
    }
    sInstall = {};
    const std::string version = update_check::latest_version();
    if (const Availability a = availability(); !a.possible) {
        fail(a.reason);
        return;
    }
    if (update_check::state() != update_check::State::Available || !core::is_release_version(version)) {
        fail("There is no update to install.");
        return;
    }
    if (!sLock.try_acquire(layout())) {
        fail(fmt::format("Another {} window is already updating this copy.", branding::kProductName));
        return;
    }
    sInstall.status.version = version;
    std::error_code ec;
    // A swap another process prepared or a trial it runs is not ours to replace.
    if (const auto stage = core::load_journal(layout()).stage; stage == core::Stage::Trial || stage == core::Stage::Swapping) {
        fail(fmt::format("The last update isn't finished yet. Restart {} and try again.", branding::kProductName));
        return;
    }
    fs::remove(layout().work_dir() / "journal", ec);
    fs::remove_all(layout().work_dir() / "new", ec);
    if (const auto space = fs::space(layout().root, ec); !ec && space.available < kNeededSpace) {
        fail("There is not enough free disk space for the update (400 MB).");
        return;
    }
    const fs::path package = layout().work_dir() / "package";
    if (const char* local = env("MPPM_UPDATE_PACKAGE")) {
        const char* digest = env("MPPM_UPDATE_DIGEST");
        if (digest == nullptr || !core::parse_digest(digest, sInstall.digest)) {
            fail("MPPM_UPDATE_DIGEST is missing or wrong.");
            return;
        }
        fs::copy_file(borealis::io::fs_path_from_utf8(local), package, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            fail("MPPM_UPDATE_PACKAGE could not be copied: " + ec.message());
            return;
        }
        start_prepare();
        return;
    }
    const auto asset = update_check::find_asset(core::asset_name(layout().package, version));
    if (!asset) {
        fail(fmt::format("v{} has no download for this system. See the release page.", version));
        return;
    }
    if (!core::parse_digest(asset->digest, sInstall.digest)) {
        fail("GitHub gave no checksum for the download, so it can't be verified. See the release page.");
        return;
    }
    sInstall.status.phase = Phase::Downloading;
    sInstall.download = borealis::http::start({
        .url            = asset->url,
        .downloadTo     = package,
        .connectTimeout = std::chrono::milliseconds(15000),
        .idleTimeout    = std::chrono::milliseconds(30000),
    });
}

void cancel() {
    if (sInstall.status.phase == Phase::Downloading) {
        sInstall.download.cancel();
    } else if (sInstall.status.phase == Phase::Preparing) {
        sInstall.prepare.cancel();
    }
}

Status poll() {
    Status& s = sInstall.status;
    if (s.phase == Phase::Downloading && sInstall.download) {
        const auto p = sInstall.download.progress();
        s.done  = p.completed;
        s.total = p.total.value_or(0);
        if (!sInstall.tooLarge && (s.done > kMaxDownload || s.total > kMaxDownload)) {
            sInstall.tooLarge = true;
            sInstall.download.cancel();
        }
        if (sInstall.download.ready()) {
            std::optional<borealis::http::Result> r;
            try {
                r = sInstall.download.try_take();
            } catch (const std::exception& e) {
                fail(std::string("The download failed: ") + e.what());
                return s;
            }
            std::error_code ec;
            if (sInstall.tooLarge) {
                fs::remove(layout().work_dir() / "package", ec);
                fail("The download is much larger than a release should be, so it was stopped.");
            } else if (!r) {
                fail("The download failed.");
            } else if (r->error == borealis::http::Error::Canceled) {
                s.phase = Phase::Canceled;
                sLock.release();
            } else if (r->error != borealis::http::Error::None || r->response.statusCode < 200 || r->response.statusCode >= 300) {
                if (r->response.statusCode >= 400) {
                    fs::remove(layout().work_dir() / "package", ec); // an error page
                }
                fail(download_failure(*r));
            } else {
                start_prepare();
            }
        }
    } else if (s.phase == Phase::Preparing && sInstall.prepare && sInstall.prepare.ready()) {
        std::optional<Prepared> r;
        try {
            r = sInstall.prepare.try_take();
        } catch (const std::exception& e) {
            fail(std::string("The update could not be prepared: ") + e.what());
            return s;
        }
        if (r && r->ok) {
            // The lock stays held, so another window does not swap the files under this one.
            s.phase = Phase::Ready;
            log(fmt::format("v{} is ready", s.version));
        } else if (r && r->canceled) {
            s.phase = Phase::Canceled;
            sLock.release();
        } else {
            fail("The update could not be prepared: " + (r ? r->error : std::string("unknown error")) + ".");
        }
    }
    return s;
}

void reset() {
    if (sInstall.status.phase == Phase::Failed || sInstall.status.phase == Phase::Canceled) {
        sInstall = {};
    }
}

void restart_and_install() {
    if (sInstall.status.phase != Phase::Ready) {
        return;
    }
    sLock.release(); // for the next process
    request_restart(RestartTarget::StartMenu);
}

void frame() {
    if (sTrial) {
        static int sFrames = 0;
        static const auto sFirst = std::chrono::steady_clock::now();
        if (++sFrames >= kConfirmFrames && std::chrono::steady_clock::now() - sFirst >= kConfirmAfter) {
            sTrial = false;
            core::Journal journal = core::load_journal(layout());
            std::string error;
            journal.stage = journal.stage == core::Stage::Trial ? core::Stage::Confirmed : journal.stage;
            if (journal.stage != core::Stage::Confirmed || !core::save_journal(layout(), journal, error)) {
                log("could not confirm the update" + (error.empty() ? std::string() : ": " + error));
            } else {
                log(fmt::format("v{} started", sTrialVersion));
#if defined(_WIN32)
                update_uninstall_entry(sTrialVersion);
#endif
                ui::push_toast({.type = "success", .title = "Updated",
                    .content = ui::escape(fmt::format("{} is now v{}.", branding::kProductName, sTrialVersion)),
                    .duration = std::chrono::seconds(6)});
            }
        }
    }
    static const bool sTest = env("MPPM_UPDATE_TEST") != nullptr;
    static bool sTestStarted = sUpdatedAtStart;
    if (sTest) {
        update_check::poll();
        if (!sTestStarted && update_check::state() == update_check::State::Available) {
            sTestStarted = true;
            begin();
        }
        if (sTestStarted && poll().phase == Phase::Ready) {
            restart_and_install();
        }
    }
}

std::string take_failure() { return std::exchange(sFailure, {}); }

} // namespace mppm::launcher::self_update
