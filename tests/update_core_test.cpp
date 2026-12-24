// Self-test of port/launcher/update_core (the self-update's file work, docs/launcher/UPDATES.md):
// `ninja -C build-pc update_core_test`, then run it. Works in a temporary folder on made-up packages;
// for the watched start it runs itself as the "new version". Exit code 0 = all passed.
#include "launcher/update_core.hpp"

#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace mppm::launcher::update_core;

namespace {

int sFailures = 0;
#define CHECK(cond)                                                                                     \
    do {                                                                                                \
        if (!(cond)) {                                                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            ++sFailures;                                                                                \
        }                                                                                               \
    } while (0)

using Files = std::vector<std::pair<std::string, std::string>>;

void write(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << data;
}
std::string read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

void put(std::string& b, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        b.push_back(static_cast<char>(v >> (8 * i) & 0xff));
    }
}

// A zip of stored entries. Names ending in '/' are folders.
std::string make_zip(const Files& files) {
    std::string out;
    std::string cd;
    for (const auto& [name, data] : files) {
        const auto crc = static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
        const auto size = static_cast<uint32_t>(data.size());
        const auto offset = static_cast<uint32_t>(out.size());
        std::string common;
        put(common, 20, 2), put(common, 0, 2), put(common, 0, 2), put(common, 0, 4), put(common, crc, 4);
        put(common, size, 4), put(common, size, 4), put(common, static_cast<uint32_t>(name.size()), 2), put(common, 0, 2);
        put(out, 0x04034b50, 4);
        out += common + name + data;
        put(cd, 0x02014b50, 4), put(cd, 20, 2);
        cd += common;
        put(cd, 0, 2), put(cd, 0, 2), put(cd, 0, 2), put(cd, 0, 4), put(cd, offset, 4);
        cd += name;
    }
    const auto cdOffset = static_cast<uint32_t>(out.size());
    out += cd;
    put(out, 0x06054b50, 4), put(out, 0, 4), put(out, static_cast<uint32_t>(files.size()), 2);
    put(out, static_cast<uint32_t>(files.size()), 2), put(out, static_cast<uint32_t>(cd.size()), 4), put(out, cdOffset, 4), put(out, 0, 2);
    return out;
}

std::string tar_entry(const std::string& name, const std::string& data, char type, int mode) {
    std::string h(512, '\0');
    std::memcpy(h.data(), name.data(), std::min<size_t>(name.size(), 100));
    std::snprintf(h.data() + 100, 8, "%07o", mode);
    std::snprintf(h.data() + 124, 12, "%011o", static_cast<unsigned>(data.size()));
    std::memset(h.data() + 148, ' ', 8);
    h[156] = type;
    std::memcpy(h.data() + 257, "ustar  ", 7);
    unsigned sum = 0;
    for (const char c : h) {
        sum += static_cast<unsigned char>(c);
    }
    std::snprintf(h.data() + 148, 8, "%06o", sum);
    return h + data + std::string((512 - data.size() % 512) % 512, '\0');
}

void write_gz(const fs::path& p, const std::string& tar) {
    fs::create_directories(p.parent_path());
    gzFile gz = gzopen(p.string().c_str(), "wb");
    gzwrite(gz, tar.data(), static_cast<unsigned>(tar.size()));
    gzclose(gz);
}

fs::path sTemp;
int sNext = 0;

Layout fresh(Package package, const char* program) {
    Layout l{package, sTemp / std::to_string(sNext++), program};
    fs::create_directories(l.work_dir());
    return l;
}

// An installed portable copy with the player's data, and a prepared newer version.
Layout installed_copy() {
    Layout l = fresh(Package::WindowsZip, "Moonsprout.exe");
    write(l.root / "Moonsprout.exe", "old program");
    write(l.root / "old.dll", "kept");
    write(l.root / "res/style.txt", "old style");
    write(l.root / "res/gone.txt", "only in the old version");
    write(l.root / "portable.txt", "the player's");
    write(l.root / "data/config.json", "settings");
    write(l.root / "data/USA/card", "save");
    write(l.root / "data/mods/a/mod.json", "mod");
    return l;
}
const Files kPackage{{"Moonsprout/", ""}, {"Moonsprout/Moonsprout.exe", "new program"}, {"Moonsprout/new.dll", "new dll"},
    {"Moonsprout/portable.txt", "from the package"}, {"Moonsprout/res/", ""}, {"Moonsprout/res/style.txt", "new style"}};

Journal prepare(const Layout& l) {
    std::string error;
    Journal j;
    j.stage = Stage::Ready;
    j.from  = "1.0.0";
    j.to    = "1.1.0";
    write(l.work_dir() / "package", make_zip(kPackage));
    CHECK(unpack(l, j.items, {}, error));
    CHECK(save_journal(l, j, error));
    return j;
}
void check_player_files(const Layout& l) {
    CHECK(read(l.root / "portable.txt") == "the player's");
    CHECK(read(l.root / "data/config.json") == "settings");
    CHECK(read(l.root / "data/USA/card") == "save");
    CHECK(read(l.root / "data/mods/a/mod.json") == "mod");
    CHECK(read(l.root / "old.dll") == "kept");
}
void check_old(const Layout& l) {
    check_player_files(l);
    CHECK(read(l.root / "Moonsprout.exe") == "old program");
    CHECK(read(l.root / "res/style.txt") == "old style");
    CHECK(fs::exists(l.root / "res/gone.txt"));
    CHECK(!fs::exists(l.root / "new.dll"));
}
void check_new(const Layout& l) {
    check_player_files(l);
    CHECK(read(l.root / "Moonsprout.exe") == "new program");
    CHECK(read(l.root / "res/style.txt") == "new style");
    CHECK(!fs::exists(l.root / "res/gone.txt"));
    CHECK(read(l.root / "new.dll") == "new dll");
}

void test_names() {
    for (const char* v : {"0.1.0", "1.20.3", "0.1.0-rc.10", "2.0.0-beta1"}) {
        CHECK(is_release_version(v));
    }
    for (const char* v : {"", "1.0", "1.0.0-", "1.0.0-dev", "0.1.0-dev+abc", "0.1.0-rc.10-9-g1cb50ec", "1.0.0/../x", "v1.0.0",
             "1.0.0-a..b", "1.0.0-a.", "1.0.0 "}) {
        CHECK(!is_release_version(v));
    }
    CHECK(is_prerelease_version("0.1.0-rc.10") && !is_prerelease_version("0.1.0") && !is_prerelease_version("0.1.0-dev"));
    CHECK(asset_name(Package::WindowsZip, "0.1.0-rc.10") == "Moonsprout-0.1.0-rc.10-windows-x64-portable.zip");
    CHECK(asset_name(Package::LinuxTarball, "1.0.0") == "Moonsprout-1.0.0-linux-x86_64.tar.gz");
    CHECK(asset_name(Package::LinuxAppImage, "1.0.0") == "Moonsprout-1.0.0-linux-x86_64.AppImage");
    CHECK(asset_name(Package::None, "1.0.0").empty());
}

void test_hash() {
    const fs::path f = sTemp / "abc";
    write(f, "abc");
    Sha256 want{};
    Sha256 have{};
    std::string error;
    CHECK(parse_digest("sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", want));
    CHECK(hash_file(f, have, {}, error) && have == want);
    write(f, "abd");
    CHECK(hash_file(f, have, {}, error) && have != want);
    CHECK(!hash_file(f, have, [] { return false; }, error));
    CHECK(!hash_file(sTemp / "missing", have, {}, error));
    CHECK(!parse_digest("", want) && !parse_digest("sha256:12", want) && !parse_digest("md5:" + std::string(64, 'a'), want));
    CHECK(!parse_digest("sha256:" + std::string(64, 'g'), want));
}

void test_unsafe_packages() {
    const Files good = kPackage;
    const auto refuses = [&](const Files& extra) {
        Files files = good;
        files.insert(files.end(), extra.begin(), extra.end());
        const Layout l = installed_copy();
        write(l.work_dir() / "package", make_zip(files));
        std::vector<Item> items;
        std::string error;
        const bool refused = !unpack(l, items, {}, error) && !error.empty();
        check_old(l);
        return refused;
    };
    CHECK(!refuses({}));
    CHECK(refuses({{"Moonsprout/../evil.txt", "x"}}));
    CHECK(refuses({{"../evil.txt", "x"}}));
    CHECK(refuses({{"/Moonsprout/evil.txt", "x"}}));
    CHECK(refuses({{"C:/evil.txt", "x"}}));
    CHECK(refuses({{"Moonsprout/res/a:b", "x"}}));
    CHECK(refuses({{"Moonsprout\\..\\..\\evil.txt", "x"}}));
    CHECK(refuses({{"Other/file.txt", "x"}}));
    CHECK(refuses({{"Moonsprout/data/config.json", "x"}}));
    CHECK(refuses({{"Moonsprout/DATA/config.json", "x"}}));
    CHECK(refuses({{"Moonsprout/data./config.json", "x"}}));
    CHECK(refuses({{"Moonsprout/.moonsprout-update/journal", "x"}}));
    CHECK(refuses({{"Moonsprout/Moonsprout.exe", "twice"}}));

    const Layout l = installed_copy();
    std::vector<Item> items;
    std::string error;
    write(l.work_dir() / "package", make_zip({{"Moonsprout/res/style.txt", "x"}}));
    CHECK(!unpack(l, items, {}, error)); // no program
    write(l.work_dir() / "package", "not a zip at all, but long enough to look at");
    CHECK(!unpack(l, items, {}, error));
    std::string damaged = make_zip(good);
    damaged[damaged.find("new program")] ^= 1;
    write(l.work_dir() / "package", damaged);
    CHECK(!unpack(l, items, {}, error)); // CRC
}

void test_swap_and_roll_back() {
    std::string error;
    {
        const Layout l = installed_copy();
        Journal j = prepare(l);
        CHECK(j.items.back().name == "Moonsprout.exe");
        check_old(l); // preparing changes nothing
        CHECK(apply(l, j, 0, error));
        CHECK(load_journal(l).stage == Stage::Trial);
        check_new(l);
        Journal again = load_journal(l); // as the next process reads it
        CHECK(again.items.size() == j.items.size() && again.from == "1.0.0" && again.to == "1.1.0");
        CHECK(roll_back(l, again, "it\ncrashed", 0, error));
        check_old(l);
        CHECK(load_journal(l).stage == Stage::RolledBack && load_journal(l).message == "it crashed");
        CHECK(roll_back(l, again, "again", 0, error)); // harmless when repeated
        check_old(l);
        clean_up(l);
        CHECK(!fs::exists(l.work_dir()));
        check_old(l);
    }
    // Stopped after any number of renames (power loss): the next start puts everything back.
    for (int steps = 0; steps <= 8; ++steps) {
        const Layout l = installed_copy();
        Journal j = prepare(l);
        for (Item& item : j.items) {
            item.had = fs::exists(l.root / item.name);
        }
        j.stage = Stage::Swapping;
        fs::create_directories(l.work_dir() / "old");
        CHECK(save_journal(l, j, error));
        int done = 0;
        for (const Item& item : j.items) {
            if (item.had && done++ < steps) {
                fs::rename(l.root / item.name, l.work_dir() / "old" / item.name);
            }
            if (done++ < steps) {
                fs::rename(l.work_dir() / "new" / item.name, l.root / item.name);
            }
        }
        Journal found = load_journal(l);
        CHECK(found.stage == Stage::Swapping);
        CHECK(roll_back(l, found, "interrupted", 0, error));
        check_old(l);
    }
    // Stopped after any number of whole items, and between the two steps of the next one: the program is
    // there all the time, and the next start knows the folder and puts everything back.
    for (size_t whole = 0; whole <= 8; ++whole) {
        for (const bool linked : {false, true}) {
            const Layout l = installed_copy();
            Journal j = prepare(l);
            if (whole > j.items.size()) {
                break;
            }
            Journal part = j;
            part.items.resize(whole);
            CHECK(apply(l, part, 0, error));
            if (linked && whole < j.items.size()) {
                std::error_code ec;
                fs::create_hard_link(l.root / j.items[whole].name, l.work_dir() / "old" / j.items[whole].name, ec);
            }
            for (size_t i = 0; i < j.items.size(); ++i) {
                j.items[i].had = i < whole ? part.items[i].had : fs::exists(l.root / j.items[i].name);
            }
            j.stage = Stage::Swapping;
            CHECK(save_journal(l, j, error));
            CHECK(fs::exists(l.program_path()));
            Journal found = load_journal(l);
            CHECK(roll_back(l, found, "interrupted", 0, error));
            check_old(l);
            CHECK(load_journal(l).stage == Stage::RolledBack);
        }
    }
    { // stopped between the two steps of putting a file back
        const Layout l = installed_copy();
        Journal j = prepare(l);
        CHECK(apply(l, j, 0, error));
        std::error_code ec;
        fs::create_hard_link(l.program_path(), l.work_dir() / "new" / l.program, ec);
        CHECK(roll_back(l, j, "interrupted", 0, error));
        check_old(l);
    }
    { // damaged journal: the old files are not thrown away
        const Layout l = installed_copy();
        Journal j = prepare(l);
        CHECK(apply(l, j, 0, error));
        write(l.work_dir() / "journal", "");
        error.clear();
        CHECK(load_journal(l, &error).stage == Stage::None && !error.empty());
        Journal found = journal_from_old(l);
        CHECK(found.stage == Stage::Swapping && found.items.back().name == "Moonsprout.exe");
        CHECK(roll_back(l, found, "interrupted", 0, error));
        CHECK(read(l.program_path()) == "old program" && read(l.root / "res/style.txt") == "old style");
        clean_up(l);
        fs::create_directories(l.work_dir());
        CHECK(journal_from_old(l).stage == Stage::None);
    }
    { // the journal can't be written (disk full): nothing has moved, and the old version just starts
        const Layout l = installed_copy();
        Journal j = prepare(l);
        fs::create_directories(l.work_dir() / "journal.tmp");
        CHECK(!apply(l, j, 0, error));
        CHECK(j.stage == Stage::Ready);
        check_old(l);
    }
#if defined(_WIN32)
    { // the player's file has another letter case; the libraries go right before the program
        Layout l = installed_copy();
        l.program = "moonsprout.EXE";
        Journal j = prepare(l);
        CHECK(std::ranges::count_if(j.items, [](const Item& i) { return i.name.ends_with("exe") || i.name.ends_with("EXE"); }) == 1);
        CHECK(j.items.back().name == "Moonsprout.exe" && j.items[j.items.size() - 2].name.ends_with(".dll"));
        CHECK(apply(l, j, 0, error));
        check_new(l);
    }
#endif
    { // a prepared file went missing: nothing is touched
        const Layout l = installed_copy();
        Journal j = prepare(l);
        fs::remove(l.work_dir() / "new/new.dll");
        CHECK(!apply(l, j, 0, error));
        CHECK(j.stage == Stage::RolledBack);
        check_old(l);
    }
#if defined(_WIN32)
    { // a file that is open without sharing stops the swap halfway: all of it goes back
        const Layout l = installed_copy();
        Journal j = prepare(l);
        std::FILE* held = _fsopen((l.root / "res/style.txt").string().c_str(), "rb", 0x10 /* _SH_DENYRW */);
        CHECK(held != nullptr);
        CHECK(!apply(l, j, 200, error));
        std::fclose(held);
        CHECK(j.stage == Stage::RolledBack);
        check_old(l);
    }
#endif
}

void test_tarball() {
    const Layout l = fresh(Package::LinuxTarball, "moonsprout");
    std::vector<Item> items;
    std::string error;
    const std::string longName = "Moonsprout/licenses/" + std::string(120, 'n') + ".txt";
    const std::string end(1024, '\0');
    const std::string good = tar_entry("Moonsprout/", "", '5', 0755) + tar_entry("Moonsprout/moonsprout", "program", '0', 0755) +
                             tar_entry("Moonsprout/res/", "", '5', 0755) + tar_entry("Moonsprout/res/a.txt", std::string(700, 'a'), '0', 0644) +
                             tar_entry("././@LongLink", longName + '\0', 'L', 0) + tar_entry(longName.substr(0, 100), "license", '0', 0644);
    write_gz(l.work_dir() / "package", good + end);
    CHECK(unpack(l, items, {}, error));
    CHECK(items.size() == 3 && items.back().name == "moonsprout");
    CHECK(read(l.work_dir() / "new/res/a.txt") == std::string(700, 'a'));
    CHECK(read(l.work_dir() / "new" / longName.substr(11)) == "license");
#if !defined(_WIN32)
    CHECK((fs::status(l.work_dir() / "new/moonsprout").permissions() & fs::perms::owner_exec) != fs::perms::none);
#endif
    for (const std::string& bad : {tar_entry("Moonsprout/link", "", '2', 0777), tar_entry("Moonsprout/hard", "", '1', 0777),
             tar_entry("Moonsprout/../../evil", "x", '0', 0644), tar_entry("/etc/evil", "x", '0', 0644)}) {
        write_gz(l.work_dir() / "package", good + bad + end);
        CHECK(!unpack(l, items, {}, error));
    }
    write_gz(l.work_dir() / "package", good.substr(0, 1400)); // cut off
    CHECK(!unpack(l, items, {}, error));
    std::string sum = good + end;
    sum[3] ^= 1; // header checksum
    write_gz(l.work_dir() / "package", sum);
    CHECK(!unpack(l, items, {}, error));
}

void test_appimage() {
    const Layout l = fresh(Package::LinuxAppImage, "My Moonsprout.AppImage");
    write(l.root / "My Moonsprout.AppImage", "old image");
    write(l.root / "other.txt", "not ours");
    write(l.work_dir() / "package", "new image");
    Journal j;
    j.stage = Stage::Ready;
    std::string error;
    CHECK(unpack(l, j.items, {}, error) && j.items.size() == 1);
    CHECK(save_journal(l, j, error) && apply(l, j, 0, error));
    CHECK(read(l.root / "My Moonsprout.AppImage") == "new image" && read(l.root / "other.txt") == "not ours");
    CHECK(roll_back(l, j, "x", 0, error) && read(l.root / "My Moonsprout.AppImage") == "old image");
}

void test_layout() {
    const fs::path root = sTemp / "layout";
#if defined(_WIN32)
    const char* name = "Moonsprout.exe";
#else
    const char* name = "moonsprout";
#endif
    write(root / name, "x");
    CHECK(detect_layout(root / name, {}, {}).package == Package::None); // some other folder
    write(root / "res/a", "x");
    write(root / "recomplauncher.json", "{}");
#if defined(_WIN32) || (defined(__linux__) && defined(__x86_64__))
    const Layout l = detect_layout(root / name, {}, {});
    CHECK(l.package != Package::None && l.root == root && l.program == name);
    CHECK(detect_layout(root / "mppm.exe", {}, {}).package == Package::None); // a local build
    // A Flatpak is told apart by the sandbox's own file, and its player gets the command to run.
    CHECK(!in_flatpak(root / "flatpak-info") && !in_flatpak(root));
    std::ofstream(root / "flatpak-info") << "[Application]\n";
    CHECK(in_flatpak(root / "flatpak-info"));
    fs::remove(root / "flatpak-info");
    CHECK(flatpak_steps("0.2.0-rc.1").find("flatpak install --user Moonsprout-0.2.0-rc.1-linux-x86_64.flatpak") != std::string::npos);
    std::string error;
    CHECK(can_write(l, error));
    // An update that stopped while res/ was away is still recognised.
    fs::rename(root / "res", root / "res-away");
    CHECK(detect_layout(root / name, {}, {}).package == Package::None);
    write(l.work_dir() / "journal", "x");
    CHECK(detect_layout(root / name, {}, {}).package == l.package);
    clean_up(l);
    fs::rename(root / "res-away", root / "res");
#endif
#if defined(__linux__) && defined(__x86_64__)
    write(root / "Game.AppImage", "x");
    write(root / "mount/usr/bin/moonsprout", "x");
    const Layout a = detect_layout(root / "mount/usr/bin/moonsprout", root / "Game.AppImage", root / "mount");
    CHECK(a.package == Package::LinuxAppImage && a.program == "Game.AppImage");
    // Started from another AppImage, whose variables are inherited.
    CHECK(detect_layout(root / name, root / "Game.AppImage", root / "mount").package == Package::LinuxTarball);
#endif
}

void test_journal_and_lock() {
    const Layout l = fresh(Package::WindowsZip, "Moonsprout.exe");
    std::string error;
    CHECK(load_journal(l, &error).stage == Stage::None && error.empty());
    write(l.work_dir() / "journal", "moonsprout-update 1\nstage trial\nfrom 1.0.0\n"); // cut off
    CHECK(load_journal(l, &error).stage == Stage::None && !error.empty());
    write(l.work_dir() / "journal", "moonsprout-update 1\nstage trial\nreplace ../x\nreplace a/b\nadd ok\nend\n");
    CHECK(load_journal(l).items.size() == 1);
    Lock a;
    Lock b;
    CHECK(a.try_acquire(l));
    CHECK(!b.try_acquire(l));
    a.release();
    CHECK(b.try_acquire(l));
}

// This program, started as the new version: argv = --child <work root> <what to do> "arg with \"quotes\"".
int child(int argc, char** argv) {
    if (argc != 5 || std::string(argv[4]) != "a \"b\" c\\") {
        return 9;
    }
    const std::string what = argv[3];
    if (what == "confirm") {
        const Layout l{Package::WindowsZip, argv[2], "Moonsprout.exe"};
        Journal j = load_journal(l);
        std::string error;
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        j.stage = Stage::Confirmed;
        if (!save_journal(l, j, error)) {
            return 8;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        return 5; // the game's own later exit code does not matter
    }
    return what == "crash" ? 3 : 0;
}

void test_trial(const fs::path& self) {
    const Layout l = fresh(Package::WindowsZip, "Moonsprout.exe");
    Journal j;
    j.stage = Stage::Trial;
    std::string error;
    const auto run = [&](const char* what) {
        CHECK(save_journal(l, j, error));
        return run_trial(l, self, {"--child", l.root.string(), what, "a \"b\" c\\"});
    };
    TrialResult r = run("crash");
    CHECK(r.started && r.ended && !r.confirmed && r.exitCode == 3);
    r = run("quit");
    CHECK(r.started && r.ended && r.confirmed && r.exitCode == 0);
    r = run("confirm");
    CHECK(r.started && r.confirmed);
    r = run_trial(l, l.root / "missing.exe", {});
    CHECK(!r.started && !r.confirmed && !r.error.empty());
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--child") == 0) {
        return child(argc, argv);
    }
    sTemp = fs::weakly_canonical(fs::temp_directory_path()) /
            ("moonsprout-update-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(sTemp);
    test_names();
    test_hash();
    test_unsafe_packages();
    test_swap_and_roll_back();
    test_tarball();
    test_appimage();
    test_layout();
    test_journal_and_lock();
    test_trial(fs::absolute(argv[0]));
    std::this_thread::sleep_for(std::chrono::milliseconds(800)); // the confirmed child still runs
    std::error_code ec;
    fs::remove_all(sTemp, ec);
    std::printf("update_core_test: %s\n", sFailures == 0 ? "all passed" : "FAILED");
    return sFailures == 0 ? 0 : 1;
}
