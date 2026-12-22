#pragma once
// The file work behind the self-update (docs/launcher/UPDATES.md): which package a copy uses, the
// SHA-256 check, unpacking, the swap, the rollback and the journal that makes them safe to
// interrupt. Host C++ only (no SDL, no borealis tasks, no UI), so tests/update_core_test.cpp runs it
// on made-up folders. self_update.hpp is the part the launcher talks to.
//
// Everything lives in one folder beside the program, "<root>/.moonsprout-update/":
//   journal     the stage, the versions and the entries being swapped (written atomically)
//   lock        held (OS lock, released by a crash too) by the process working on the update
//   package     the download
//   new/        the unpacked, verified new version
//   old/        the replaced version, until the new one has started
// The swap only renames, so the folder must be on the program's own volume.

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::launcher::update_core {

namespace fs = std::filesystem;

enum class Package {
    None,
    WindowsZip,    // Moonsprout-<v>-windows-x64-portable.zip (installed copies use it too)
    LinuxTarball,  // Moonsprout-<v>-linux-x86_64.tar.gz
    LinuxAppImage, // Moonsprout-<v>-linux-x86_64.AppImage
};

// "1.2.0" or "1.2.0-rc.1", exactly what release.yml accepts for a tag (without the "v"). False for
// development builds ("0.1.0-dev", "0.1.0-rc.10-9-g1cb50ec") and for anything unsafe in a file name.
bool is_release_version(std::string_view version);
// True for a release version with a prerelease part.
bool is_prerelease_version(std::string_view version);

// The release file for a package, "" for None.
std::string asset_name(Package package, std::string_view version);

using Sha256 = std::array<uint8_t, 32>;
// "sha256:<64 hex digits>", as GitHub reports it. False for anything else.
bool parse_digest(std::string_view digest, Sha256& out);
// Called now and then during long work; return false to stop.
using KeepGoing = std::function<bool()>;
bool hash_file(const fs::path& file, Sha256& out, const KeepGoing& keepGoing, std::string& error);

inline constexpr const char* kWorkFolder = ".moonsprout-update";

struct Layout {
    Package package = Package::None;
    fs::path root;       // the folder that holds the program
    fs::path program;    // file name of the program in it ("Moonsprout.exe", "moonsprout", the AppImage)
    fs::path work_dir() const { return root / kWorkFolder; }
    fs::path program_path() const { return root / program; }
};

// Recognises a released copy from the running executable. `appImage` and `appDir` are $APPIMAGE and
// $APPDIR (empty when unset); they count only when the executable is inside `appDir`, because both
// are inherited by programs started from another AppImage. Package::None: not a released copy.
Layout detect_layout(const fs::path& executable, const fs::path& appImage, const fs::path& appDir);

// Whether this process runs in a Flatpak sandbox: each one has the file /.flatpak-info
// (flatpak-metadata(5)). The program is read-only there, so it never replaces itself.
bool in_flatpak(const fs::path& infoFile = "/.flatpak-info");
// What a Flatpak player does to get `version`: it ships as a file on the release page, not from a
// remote, so nothing else updates it.
std::string flatpak_steps(std::string_view version);

// Creates the work folder and proves a file can be renamed between it and the root.
bool can_write(const Layout& layout, std::string& error);

enum class Stage {
    None,       // no journal
    Ready,      // new/ is complete and verified: swap at the next start
    Swapping,   // the swap started; a process that finds this rolls it back
    Trial,      // the new version is in place and has not proved itself yet
    Confirmed,  // it has: old/ can go
    RolledBack, // the old version is back; `message` says why
};

struct Item {
    std::string name; // top-level entry of the package (UTF-8)
    bool had = false; // the root had one, now in old/
};

struct Journal {
    Stage stage = Stage::None;
    std::string from;
    std::string to;
    int starts = 0; // unsupervised starts of the new version during Trial
    std::vector<Item> items; // the program is always last
    std::string message;
};

// A missing file is Stage::None; a damaged one too, with `error` set.
Journal load_journal(const Layout& layout, std::string* error = nullptr);
// For a damaged journal: a Swapping one that puts back everything in old/, or stage None when that is empty.
Journal journal_from_old(const Layout& layout);
bool save_journal(const Layout& layout, const Journal& journal, std::string& error);

// Unpacks work_dir()/package into new/ and lists its top-level entries. Refuses unsafe paths, links,
// entries outside the package's "Moonsprout/" folder, anything that would land on the player's data
// ("data"), and a package without the program. "portable.txt" is left out: whether a copy is portable
// is the player's choice, and never changes with an update.
bool unpack(const Layout& layout, std::vector<Item>& items, const KeepGoing& keepGoing, std::string& error);

// The swap. Expects Stage::Ready; leaves Stage::Trial, or Stage::RolledBack with the old files back
// in place. `retryMs`: how long a rename may keep failing (the previous process still exiting, a
// virus scanner reading the new files).
bool apply(const Layout& layout, Journal& journal, int retryMs, std::string& error);

// Puts the old version back from Swapping or Trial. Safe to repeat after an interruption. Returns
// false when a file could not be moved; old/ is then kept, and the next start tries again.
bool roll_back(const Layout& layout, Journal& journal, const std::string& reason, int retryMs, std::string& error);

// Removes the work folder, except what the OS still holds. The lock must be released first.
void clean_up(const Layout& layout);

// The lock file. Released when destroyed, and by the OS if the process dies.
class Lock {
public:
    Lock() = default;
    ~Lock() { release(); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    bool try_acquire(const Layout& layout);
    void release();
    bool held() const { return mHandle != kNone; }

private:
    static constexpr intptr_t kNone = -1;
    intptr_t mHandle = kNone;
};

// Starts `program` with `arguments` (UTF-8, without the program name) and waits until it either
// writes Stage::Confirmed or ends. Ending with code 0 counts as confirmed: the player closed it or it
// restarted itself. `exitCode` is meaningful when `ended`.
struct TrialResult {
    bool started = false;
    bool confirmed = false;
    bool ended = false;
    int exitCode = 0;
    std::string error;
};
// On POSIX it returns only once the program ended, so whoever started this process (a terminal,
// Steam) keeps seeing it run; on Windows it returns at the confirmation, as a restart does there.
TrialResult run_trial(const Layout& layout, const fs::path& program, const std::vector<std::string>& arguments);

} // namespace mppm::launcher::update_core
