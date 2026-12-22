// The mod browser's list, version rules and mod installs (docs/mods/INDEX.md), with made-up mods in a
// temporary folder. No network, no game data. Build: `ninja -C build-pc mod_browser_test`, then run it.
#include "launcher/mod_package.hpp"
#include "mods/pure/mod_index.hpp"
#include "mods/pure/modset.hpp"
#include "mods/pure/sha256.hpp"

#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace pure = mppm::mods::pure;
namespace pkg = mppm::launcher::mod_package;

static int sFailed = 0;
#define CHECK(cond)                                                                                                    \
	do {                                                                                                               \
		if (!(cond)) {                                                                                                 \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);                                              \
			++sFailed;                                                                                                 \
		}                                                                                                              \
	} while (0)

static const char* kSha = "0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789abcdef";

static std::string entry(const std::string& id, const std::string& extra = "", const std::string& download = "https://example.com/a.zip")
{
	return "{\"id\":\"" + id + "\",\"version\":\"1.0.0\",\"download\":\"" + download + "\",\"size\":10,\"sha256\":\"" + kSha + "\"" + extra + "}";
}
static pure::ModIndex parse(const std::string& mods, bool local = false)
{
	return pure::parse_index("{\"format\":1,\"mods\":[" + mods + "]}", "0.1.0-rc.10", local);
}

static void test_index()
{
	const pure::ModIndex empty = parse("");
	CHECK(empty.ok && empty.mods.empty() && empty.skipped.empty());

	const pure::ModIndex good = parse(entry("zed") + "," + entry("alpha", ",\"name\":\"\\u0007Beta\",\"mppm\":\">=0.1\",\"future\":[1]") + ","
	                                  + entry("next", ",\"mppm\":\">=0.2\""));
	CHECK(good.ok && good.mods.size() == 3 && good.skipped.empty());
	if (good.mods.size() == 3) {
		CHECK(good.mods[0].id == "alpha" && good.mods[0].name == "Beta" && good.mods[0].compatible);
		CHECK(good.mods[1].id == "next" && !good.mods[1].compatible);
		CHECK(good.mods[2].name == "zed" && good.mods[2].size == 10 && good.mods[2].sha256[0] == 0x01 && good.mods[2].sha256[7] == 0xef);
	}

	// One bad entry leaves the others.
	const std::vector<std::string> bad = {
		"3", "{}", entry("Upper"), entry("../up"), entry("con"), entry(""), entry("a.b"),
		entry("x", ",\"name\":5"), entry("x", ",\"name\":\"" + std::string(65, 'n') + "\""), entry("x", ",\"mppm\":\"1\""),
		entry("x", ",\"affects\":\"code\""), entry("x", ",\"homepage\":\"javascript:alert(1)\""),
		entry("x", "", "http://example.com/a.zip"), entry("x", "", "file:///c:/a.zip"), entry("x", "", "a.zip"),
		entry("x", "", "https://user@example.com/a.zip"), entry("x", "", "https://example.com/a b.zip"), entry("x", "", "https:///a.zip"),
		"{\"id\":\"x\",\"version\":\"1\",\"download\":\"https://e.com/a\",\"size\":1,\"sha256\":\"" + std::string(kSha) + "\"}",
		"{\"id\":\"x\",\"version\":\"1.0.0\",\"download\":\"https://e.com/a\",\"size\":-1,\"sha256\":\"" + std::string(kSha) + "\"}",
		"{\"id\":\"x\",\"version\":\"1.0.0\",\"download\":\"https://e.com/a\",\"size\":999999999999,\"sha256\":\"" + std::string(kSha) + "\"}",
		"{\"id\":\"x\",\"version\":\"1.0.0\",\"download\":\"https://e.com/a\",\"size\":1,\"sha256\":\"12\"}",
	};
	for (const std::string& e : bad) {
		const pure::ModIndex index = parse(e + "," + entry("good"));
		const bool ok = index.ok && index.mods.size() == 1 && index.skipped.size() == 1 && index.mods[0].id == "good";
		if (!ok) std::printf("entry: %s\n", e.c_str());
		CHECK(ok);
	}
	const pure::ModIndex twice = parse(entry("a") + "," + entry("a"));
	CHECK(twice.mods.size() == 1 && twice.skipped.size() == 1);

	// A list on this computer may name a file next to it, but no other address.
	CHECK(parse(entry("x", "", "a.zip"), true).mods.size() == 1);
	CHECK(parse(entry("x", "", "http://example.com/a.zip"), true).mods.empty());

	for (const char* text : {"", "[]", "{", "{\"mods\":[]}", "{\"format\":\"1\",\"mods\":[]}", "{\"format\":2,\"mods\":[]}",
	                         "{\"format\":1}", "{\"format\":1,\"mods\":{}}", "\xff\xfe", "<html>404</html>"}) {
		const pure::ModIndex index = pure::parse_index(text, "0.1.0", false);
		CHECK(!index.ok && !index.error.empty() && index.mods.empty());
	}
	CHECK(!pure::parse_index(std::string(pure::kIndexMaxBytes + 1, ' '), "0.1.0", false).ok);
	CHECK(!pure::parse_index("{\"format\":1,\"mods\":" + std::string(100000, '['), "0.1.0", false).ok);
}

static void test_versions()
{
	const char* order[] = {"0.9.9", "1.0.0-alpha", "1.0.0-alpha.1", "1.0.0-alpha.beta", "1.0.0-beta", "1.0.0-beta.2", "1.0.0-beta.11",
	                       "1.0.0-rc.1", "1.0.0", "1.0.1", "1.2.0", "1.10.0", "2.0.0", "99999999999999999999.0.0"};
	const int count = static_cast<int>(std::size(order));
	for (int a = 0; a < count; a++) {
		for (int b = 0; b < count; b++) {
			CHECK(pure::compare_semver(order[a], order[b]) == (a < b ? -1 : a > b ? 1 : 0));
		}
	}
	CHECK(pure::compare_semver("1.0.0+a", "1.0.0+b") == 0);

	pure::ModIndex index = parse(entry("a") + "," + entry("b") + "," + entry("c", ",\"mppm\":\">=9\"") + "," + entry("d") + "," + entry("e"));
	const auto mod = [](const char* id, const char* version) {
		mppm::mods::ModInfo info;
		info.id      = id;
		info.version = version;
		return info;
	};
	const auto updates = pure::find_updates({mod("a", "0.9.0"), mod("b", "1.0.0"), mod("c", "0.1.0"), mod("d", "2.0.0"), mod("e", ""), mod("z", "0.1.0")}, index);
	CHECK(updates.size() == 1 && updates[0].id == "a" && updates[0].from == "0.9.0" && updates[0].to == "1.0.0");
}

// ---- Installs ----

struct ZipFile {
	std::string name;
	std::string data;
	uint32_t claimedSize = UINT32_MAX; // the size the zip states; the real one by default
};

static void put(std::string& out, uint32_t value, int bytes)
{
	for (int i = 0; i < bytes; i++) out += static_cast<char>(value >> (8 * i));
}

static std::string make_zip(const std::vector<ZipFile>& files)
{
	std::string body, dir;
	for (const ZipFile& f : files) {
		const uint32_t crc    = crc32(0, reinterpret_cast<const Bytef*>(f.data.data()), static_cast<uInt>(f.data.size()));
		const uint32_t size   = static_cast<uint32_t>(f.data.size());
		const uint32_t stated = f.claimedSize == UINT32_MAX ? size : f.claimedSize;
		const uint32_t offset = static_cast<uint32_t>(body.size());
		const auto common = [&](std::string& out) {
			put(out, 20, 2), put(out, 0, 2), put(out, 0, 2), put(out, 0, 4), put(out, crc, 4), put(out, size, 4), put(out, stated, 4);
			put(out, static_cast<uint32_t>(f.name.size()), 2), put(out, 0, 2);
		};
		put(body, 0x04034b50, 4), common(body), body += f.name + f.data;
		put(dir, 0x02014b50, 4), put(dir, 20, 2), common(dir), put(dir, 0, 2), put(dir, 0, 2), put(dir, 0, 2), put(dir, 0, 4), put(dir, offset, 4);
		dir += f.name;
	}
	const uint32_t at = static_cast<uint32_t>(body.size());
	body += dir;
	put(body, 0x06054b50, 4), put(body, 0, 4), put(body, static_cast<uint32_t>(files.size()), 2), put(body, static_cast<uint32_t>(files.size()), 2);
	put(body, static_cast<uint32_t>(dir.size()), 4), put(body, at, 4), put(body, 0, 2);
	return body;
}

static void write(const fs::path& path, const std::string& data)
{
	fs::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary).write(data.data(), static_cast<std::streamsize>(data.size()));
}
static std::string read(const fs::path& path)
{
	std::ifstream in(path, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

static std::string manifest(const std::string& version, const std::string& files, const std::string& id = "my-mod")
{
	return "{\"id\":\"" + id + "\",\"version\":\"" + version + "\",\"files\":[" + files + "]}";
}

static fs::path sRoot, sMods;
static bool sKeepGoing = true;

static pkg::Result install(const std::string& zip, const std::string& version = "1.0.0", bool damaged = false)
{
	pure::IndexMod want;
	want.id      = "my-mod";
	want.version = version;
	want.size    = zip.size();
	want.sha256  = pure::Sha256::of(zip.data(), zip.size());
	std::string file = zip;
	if (damaged) file[file.size() / 2] ^= 1;
	write(pkg::download_path(sMods, want.id), file);
	const pkg::Result result = pkg::install(sMods, want, "0.1.0", [] { return sKeepGoing; });
	CHECK(!fs::exists(sMods / ".download") && !fs::exists(sMods / ".staging")); // nothing is left behind
	CHECK(result.ok == result.error.empty());
	return result;
}

static void test_install()
{
	const std::string kFile = "files/user/mppm/test.bin";
	const std::string kList = "\"" + kFile + "\"";
	const fs::path mod      = sMods / "my-mod";

	// Refused: nothing is installed and nothing is written outside the mods folder.
	const std::vector<std::pair<const char*, std::string>> refused = {
		{"no zip", "this is not a zip file at all"},
		{"no mod.json", make_zip({{kFile, "one"}})},
		{"mod.json too deep", make_zip({{"a/b/mod.json", manifest("1.0.0", kList)}, {"a/b/" + kFile, "one"}})},
		{"two mods", make_zip({{"a/mod.json", manifest("1.0.0", kList)}, {"b/mod.json", manifest("1.0.0", kList)}})},
		{"file twice", make_zip({{"mod.json", manifest("1.0.0", kList)}, {kFile, "one"}, {kFile, "two"}})},
		{"broken mod.json", make_zip({{"mod.json", "{"}, {kFile, "one"}})},
		{"other id", make_zip({{"mod.json", manifest("1.0.0", kList, "other")}, {kFile, "one"}})},
		{"other version", make_zip({{"mod.json", manifest("1.0.1", kList)}, {kFile, "one"}})},
		{"missing file", make_zip({{"mod.json", manifest("1.0.0", kList)}})},
		{"path up", make_zip({{"mod.json", manifest("1.0.0", "\"../../escape.txt\"")}, {"../../escape.txt", "x"}})},
		{"path up inside files", make_zip({{"mod.json", manifest("1.0.0", "\"files/../../../escape.txt\"")}, {"files/../../../escape.txt", "x"}})},
		{"absolute", make_zip({{"mod.json", manifest("1.0.0", "\"/escape.txt\"")}, {"/escape.txt", "x"}})},
		{"drive", make_zip({{"mod.json", manifest("1.0.0", "\"files/c:/escape.txt\"")}, {"files/c:/escape.txt", "x"}})},
		{"backslash", make_zip({{"mod.json", manifest("1.0.0", "\"files/..\\\\..\\\\escape.txt\"")}, {"files/..\\..\\escape.txt", "x"}})},
		{"device", make_zip({{"mod.json", manifest("1.0.0", "\"files/con.txt\"")}, {"files/con.txt", "x"}})},
		{"same path in other case", make_zip({{"mod.json", manifest("1.0.0", kList + ",\"files/user/mppm/TEST.bin\"")}, {kFile, "1"}, {"files/user/mppm/TEST.bin", "2"}})},
		{"longer than stated", make_zip({{"mod.json", manifest("1.0.0", kList)}, {kFile, std::string(5000, 'x'), 10}})},
		{"huge", make_zip({{"mod.json", manifest("1.0.0", kList)}, {kFile, "x", 0x7fffffff}})},
	};
	for (const auto& [what, zip] : refused) {
		const pkg::Result r = install(zip);
		std::printf("refused %-24s %s\n", what, r.error.c_str());
		CHECK(!r.ok && !r.canceled);
		CHECK(!fs::exists(mod));
	}
	const std::string v1 = make_zip({{"mod.json", manifest("1.0.0", kList)}, {kFile, "one"}, {"readme.txt", "not listed"}, {"../../escape.txt", "x"}});
	CHECK(!install(v1, "1.0.0", true).ok); // one changed bit
	CHECK(!fs::exists(mod));
	sKeepGoing = false;
	CHECK(install(v1).canceled);
	sKeepGoing = true;
	CHECK(!fs::exists(mod));

	// Installed: only what mod.json lists, load order untouched.
	write(sMods / "load_order.txt", "-other\n");
	const pkg::Result first = install(v1);
	if (!first.ok) std::printf("install: %s\n", first.error.c_str());
	CHECK(first.ok);
	CHECK(read(mod / kFile) == "one" && fs::exists(mod / "mod.json") && !fs::exists(mod / "readme.txt"));
	CHECK(read(sMods / "load_order.txt") == "-other\n");
	const auto found = pkg::installed(sMods);
	CHECK(found.size() == 1 && found[0].id == "my-mod" && found[0].version == "1.0.0");

	// Updated from a zip with a top folder: the old copy, with the player's own file, is kept aside.
	write(mod / "notes.txt", "mine");
	const std::string v2 = make_zip({{"My Mod/mod.json", manifest("2.0.0", kList)}, {"My Mod/" + kFile, "two"}});
	CHECK(install(v2, "2.0.0").ok);
	CHECK(read(mod / kFile) == "two" && !fs::exists(mod / "notes.txt"));
	CHECK(read(sMods / ".previous" / "my-mod" / "notes.txt") == "mine" && read(sMods / ".previous" / "my-mod" / kFile) == "one");
	const pure::FullScan scan = pure::scan_dir(sMods, "0.1.0", {});
	CHECK(scan.scan.mods.size() == 2); // my-mod and the listed "other" without a folder: dot folders are not mods

	// A failed update leaves the installed version.
	CHECK(!install(make_zip({{"mod.json", manifest("3.0.0", kList)}}), "3.0.0").ok);
	CHECK(read(mod / kFile) == "two");

	// A linked mod folder is the author's own working copy: never replaced.
	std::error_code ec;
	fs::rename(mod, sRoot / "work", ec);
	fs::create_directory_symlink(sRoot / "work", mod, ec);
#if defined(_WIN32)
	if (ec) { // a junction needs no permission
		const std::string command = "mklink /J \"" + mod.string() + "\" \"" + (sRoot / "work").string() + "\" >nul";
		if (std::system(command.c_str()) == 0) ec.clear();
	}
#endif
	if (!ec) {
		CHECK(!install(v1).ok);
		CHECK(read(sRoot / "work" / kFile) == "two");
	} else {
		std::printf("skipped: links need a permission here\n");
	}
	for (const auto& e : fs::recursive_directory_iterator(sRoot.parent_path())) {
		CHECK(e.path().filename() != "escape.txt");
	}
}

// Stops and refusals around the swap itself.
static void test_swap()
{
	fs::remove_all(sMods);
	const auto text = [](const fs::path& p) { std::string s; mppm::mods::pure::read_file(p, 1 << 20, &s); return s; };
	const auto put = [](const fs::path& p, const std::string& s) { fs::create_directories(p.parent_path()); std::ofstream(p, std::ios::binary) << s; };
	const fs::path live = sMods / "my-mod/mod.json", prev = sMods / ".previous/my-mod/mod.json", stage = sMods / ".staging";
	const auto reset = [&] {
		fs::remove_all(sMods);
		put(live, "two");
		put(prev, "one");
		put(stage / "my-mod/mod.json", "three");
	};
	pkg::Result r;
	// A mod that is new, but still on in load_order.txt, is switched off.
	put(sMods / "load_order.txt", "other\nmy-mod\n");
	put(stage / "my-mod/mod.json", "new");
	CHECK(pkg::commit(sMods, "my-mod", r) == pkg::Commit::Done && !r.replaced && text(live) == "new");
	const std::string order = text(sMods / "load_order.txt");
	CHECK(order.find("\n-my-mod") != std::string::npos && order.find("\nother") != std::string::npos);
	// Replacing keeps the last version in .previous.
	reset();
	CHECK(pkg::commit(sMods, "my-mod", r) == pkg::Commit::Done && r.replaced);
	CHECK(text(live) == "three" && text(prev) == "two" && !fs::exists(stage));
	// Stopped after each rename: the next start has the old version, or the finished new one.
	for (int steps = 0; steps <= 3; ++steps) {
		reset();
		put(stage / ".swap", "my-mod");
		if (steps > 0) fs::rename(sMods / ".previous/my-mod", stage / ".older");
		if (steps > 1) fs::rename(sMods / "my-mod", sMods / ".previous/my-mod");
		if (steps > 2) fs::rename(stage / "my-mod", sMods / "my-mod");
		pkg::recover(sMods);
		CHECK(text(live) == (steps > 2 ? "three" : "two") && text(prev) == (steps > 2 ? "two" : "one") && !fs::exists(stage));
	}
	// A mod the player deleted does not come back from .previous.
	reset();
	fs::remove_all(sMods / "my-mod");
	pkg::recover(sMods);
	CHECK(!fs::exists(live) && text(prev) == "one");
#if defined(_WIN32)
	// A file that is open stops it: everything stays, .previous too.
	reset();
	std::FILE* held = std::fopen(live.string().c_str(), "rb");
	CHECK(pkg::commit(sMods, "my-mod", r) == pkg::Commit::Busy && !r.error.empty());
	std::fclose(held);
	CHECK(text(live) == "two" && text(prev) == "one");
	CHECK(pkg::commit(sMods, "my-mod", r) == pkg::Commit::Done && text(live) == "three" && text(prev) == "two");
#endif
	fs::remove_all(sMods);
}

int main()
{
	// Two levels, so "../.." from the mods folder still lands inside the test's own folder.
	const fs::path base = fs::temp_directory_path() / "mppm_mod_browser_test";
	fs::remove_all(base);
	sRoot = base / "a" / "b";
	sMods = sRoot / "mods";
	fs::create_directories(sMods);
	test_index();
	test_versions();
	test_install();
	test_swap();
	fs::remove_all(base);
	std::printf(sFailed == 0 ? "mod_browser_test: all passed\n" : "mod_browser_test: %d failed\n", sFailed);
	return sFailed == 0 ? 0 : 1;
}
