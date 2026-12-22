// p2mods_selftest: the mods that come with Moonsprout (port/launcher/res/mods/, docs/mods/README.md
// section 12). The lookup, the off-by-default rule, the player's choice across an update and a mod
// with the same id in the mods folder are tested with made-up mods; every real bundled mod must pass
// the checks a mod gets before it loads.
#include "test.hpp"

#include "pure/modset.hpp"

#include <mppm_version.h> // generated at configure time (CMakeLists.txt)

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

#if defined(_WIN32)
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

using namespace mppm::mods;
using namespace mppm::mods::pure;
namespace fs = std::filesystem;

namespace {

struct TempDir {
	fs::path path;
	explicit TempDir(const char* tag)
	    : path(fs::temp_directory_path() / (std::string("p2mods_bundled_") + tag + "_" + std::to_string((long)getpid())))
	{
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempDir()
	{
		std::error_code ec;
		fs::remove_all(path, ec);
	}
};

void write(const fs::path& p, const std::string& text)
{
	fs::create_directories(p.parent_path());
	std::ofstream(p, std::ios::binary) << text;
}

void make_mod(const fs::path& root, const std::string& id, const std::string& version, const std::string& body)
{
	write(root / id / "mod.json",
	      R"({"id":")" + id + R"(","version":")" + version + R"(","files":["files/user/mppm/)" + id + R"(.txt"]})");
	write(root / id / ("files/user/mppm/" + id + ".txt"), body);
}

ScanOptions with(const fs::path& bundled)
{
	ScanOptions o;
	o.bundledDir = bundled;
	return o;
}

const ModInfo* find(const Scan& s, const std::string& id)
{
	const ModInfo* found = nullptr;
	for (const ModInfo& m : s.mods) {
		if (m.id != id) continue;
		MODS_CHECK(found == nullptr); // each id once
		found = &m;
	}
	return found;
}

bool warns(const ModInfo& m, const char* text)
{
	return std::any_of(m.issues.begin(), m.issues.end(),
	                   [&](const Issue& i) { return i.severity == Severity::Warning && i.message == text; });
}

} // namespace

MODS_TEST(bundled_off_by_default)
{
	TempDir t("off");
	make_mod(t.path / "game", "alpha", "1.0.0", "a");
	make_mod(t.path / "game", "beta", "1.0.0", "b");
	write(t.path / "game/README.md", "not a mod");
	write(t.path / "game/load_order.txt", "alpha\n"); // never read

	// No mods folder at all: the bundled mods are listed, and off.
	const Scan none = scan_dir(t.path / "mods", "0.1.0", with(t.path / "game")).scan;
	MODS_CHECK(!none.exists);
	MODS_CHECK_EQ(none.mods.size(), (size_t)2);
	for (const ModInfo& m : none.mods) MODS_CHECK(m.bundled && m.present && m.valid && !m.listed && !m.enabled);
	MODS_CHECK_EQ(none.enabledValid, 0);
	MODS_CHECK(none.modsHash == Hash{});
	MODS_CHECK(none.setBytes.empty());

	// With the player's own mod: the same hash with and without the bundled ones, which come last.
	make_mod(t.path / "mods", "zeta", "1.0.0", "z");
	write(t.path / "mods/load_order.txt", "zeta\n-alpha\n");
	const Scan with_ = scan_dir(t.path / "mods", "0.1.0", with(t.path / "game")).scan;
	const Scan without = scan_dir(t.path / "mods", "0.1.0", {}).scan;
	MODS_CHECK_EQ(with_.enabledValid, 1);
	MODS_CHECK(with_.modsHash == without.modsHash);
	MODS_CHECK_EQ(with_.mods.back().id, std::string("beta"));
	const ModInfo* alpha = find(with_, "alpha");
	MODS_CHECK(alpha != nullptr && alpha->bundled && alpha->present && alpha->listed && !alpha->enabled);

	// --no-mods lists nothing.
	ScanOptions off = with(t.path / "game");
	off.off = true;
	MODS_CHECK(scan_dir(t.path / "mods", "0.1.0", off).scan.mods.empty());
}

MODS_TEST(bundled_choice_survives_update)
{
	TempDir t("update");
	make_mod(t.path / "v1", "alpha", "1.0.0", "a");
	make_mod(t.path / "v1", "gone", "1.0.0", "g");
	make_mod(t.path / "v2", "alpha", "1.1.0", "a2");
	make_mod(t.path / "v2", "fresh", "1.0.0", "f");
	write(t.path / "mods/load_order.txt", "alpha\n-gone\n");

	const Scan v1 = scan_dir(t.path / "mods", "0.1.0", with(t.path / "v1")).scan;
	const Scan v2 = scan_dir(t.path / "mods", "0.2.0", with(t.path / "v2")).scan;
	MODS_CHECK_EQ(v1.enabledValid, 1);
	MODS_CHECK_EQ(v2.enabledValid, 1);
	const ModInfo* alpha = find(v2, "alpha");
	MODS_CHECK(alpha != nullptr && alpha->enabled && alpha->version == "1.1.0" && alpha->dir == t.path / "v2/alpha");
	MODS_CHECK(v1.modsHash != v2.modsHash); // players on different versions do not match
	const ModInfo* fresh = find(v2, "fresh");
	MODS_CHECK(fresh != nullptr && !fresh->enabled);
	const ModInfo* gone = find(v2, "gone"); // no longer shipped: missing, like a deleted folder
	MODS_CHECK(gone != nullptr && !gone->present && !gone->enabled);
}

MODS_TEST(bundled_same_id_as_installed)
{
	TempDir t("same");
	make_mod(t.path / "game", "alpha", "1.0.0", "bundled");
	make_mod(t.path / "mods", "alpha", "9.0.0", "installed");

	const Scan off = scan_dir(t.path / "mods", "0.1.0", with(t.path / "game")).scan;
	MODS_CHECK_EQ(off.mods.size(), (size_t)1);
	MODS_CHECK(!off.mods[0].enabled && !off.mods[0].bundled && warns(off.mods[0], kReplacesBundled));

	write(t.path / "mods/load_order.txt", "alpha\n");
	const Scan on = scan_dir(t.path / "mods", "0.1.0", with(t.path / "game")).scan;
	MODS_CHECK_EQ(on.mods.size(), (size_t)1);
	MODS_CHECK(on.mods[0].enabled && on.mods[0].valid && on.mods[0].version == "9.0.0");
	MODS_CHECK(on.modsHash == scan_dir(t.path / "mods", "0.1.0", {}).scan.modsHash);

	// A broken copy is reported, not quietly swapped for the bundled one.
	write(t.path / "mods/alpha/mod.json", "{");
	const Scan broken = scan_dir(t.path / "mods", "0.1.0", with(t.path / "game")).scan;
	MODS_CHECK_EQ(broken.mods.size(), (size_t)1);
	MODS_CHECK(!broken.mods[0].bundled && !broken.mods[0].valid);
	MODS_CHECK_EQ(broken.enabledValid, 0);
}

// The player's copy counts even when its folder is past the limit of folders that are read, and a
// mods folder that is the game's own (--mods-dir) does not replace itself.
MODS_TEST(bundled_mods_edge_cases)
{
	TempDir t("edge");
	make_mod(t.path / "game", "zzz", "1.0.0", "a");
	for (size_t i = 0; i < kMaxModFolders; i++) fs::create_directories(t.path / "mods" / ("a" + std::to_string(i)));
	fs::create_directories(t.path / "mods/zzz");
	const Scan full = scan_dir(t.path / "mods", "0.1.0", with(t.path / "game")).scan;
	MODS_CHECK_EQ(full.mods.size(), (size_t)kMaxModFolders);
	MODS_CHECK(std::none_of(full.mods.begin(), full.mods.end(), [](const ModInfo& m) { return m.id == "zzz"; }));

	const Scan same = scan_dir(t.path / "game", "0.1.0", with(t.path / "game")).scan;
	MODS_CHECK_EQ(same.mods.size(), (size_t)1);
	MODS_CHECK(!same.mods[0].bundled && same.mods[0].issues.empty());
}

// The mods in port/launcher/res/mods/.
MODS_TEST(bundled_mods_are_valid)
{
	const fs::path dir = MPPM_BUNDLED_MODS_DIR;
	std::error_code ec;
	if (!fs::is_directory(dir, ec)) return; // none yet
	const Scan s = scan_dir(fs::temp_directory_path() / "p2mods_no_such_folder", MPPM_VERSION_STRING, with(dir)).scan;
	for (const ModInfo& m : s.mods) {
		for (const Issue& i : m.issues) mods_test::fail(__FILE__, __LINE__, m.id + ": " + i.path + ": " + i.message);
		MODS_CHECK(m.valid);
		// The Mods window shows these, and every one of them is the game's own text.
		MODS_CHECK(m.name != m.id && !m.author.empty() && !m.description.empty());
	}
	// Every folder is a mod, and Android's packager would leave out folders that start with '_'.
	size_t folders = 0;
	for (const auto& e : fs::directory_iterator(dir)) folders += e.is_directory();
	MODS_CHECK_EQ(s.mods.size(), folders);
	for (const auto& e : fs::recursive_directory_iterator(dir)) {
		const std::string name = e.path().filename().string();
		if (name[0] == '_' || name[0] == '.') mods_test::fail(__FILE__, __LINE__, "not packaged on Android: " + e.path().string());
	}
}
