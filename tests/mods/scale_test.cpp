// p2mods_selftest: the "scale" key of mod.json (docs/mods/README.md section 5a) and the Hard Mode
// mod. The parameter file here is made up in the shape of the game's.
#include "test.hpp"

#include "pure/archive_index.hpp"
#include "pure/manifest.hpp"
#include "pure/modset.hpp"
#include "pure/scale.hpp"

#include <algorithm>
#include <filesystem>
#include <string>

using namespace mppm::mods;
using namespace mppm::mods::pure;
namespace fs = std::filesystem;

namespace {

const std::string kParm = "# first {fp00} 4 9.0\r\n{\r\n\t{s000} 4 0.500000 \t# note\r\n\t{fp00} 4 7.000000\r\n\t{_eof} \r\n}\r\n"
                          "# second\r\n{\r\n\t{fp00} 4 200.000000 \t# \x83\x89\x83\x43\x83\x74\r\n\t{fp24} 4 10.000000\r\n"
                          "\t{ip01} 4 3 \t# whole\r\n\t{_eof} \r\n}\r\n"
                          "{\r\n\t{fp00} 4 1.000000\r\n\t{_eof} \r\n}\r\n";

std::string scaled(const std::string& text, const std::vector<ScaleValue>& v)
{
	std::string out, error;
	return apply_scale(text, v, &out, &error) ? out : "error: " + error;
}

std::string swap(std::string s, const std::string& a, const std::string& b)
{
	const size_t at = s.find(a);
	return at == std::string::npos ? "(not found)" : s.replace(at, a.size(), b);
}

Manifest mf(const std::string& scale)
{
	return parse_manifest(R"({"id":"m","version":"1.0.0","scale":)" + scale + "}", "m", "0.1.0");
}

} // namespace

MODS_TEST(scale_changes_only_the_numbers)
{
	const std::string want = swap(swap(kParm, "200.000000", "300.000000"), "10.000000", "20.000000");
	MODS_CHECK_EQ(scaled(kParm, {{2, "fp00", 1500}, {2, "fp24", 2000}}), want);
	MODS_CHECK_EQ(scaled(kParm, {{2, "fp00", 1000}}), kParm);
	MODS_CHECK_EQ(scaled(kParm, {{3, "fp00", 1}}), swap(kParm, "4 1.000000", "4 0.001000"));
	MODS_CHECK_EQ(scaled(kParm, {{2, "ip01", 1500}}), swap(kParm, "4 3 ", "4 5 ")); // 4.5 rounds up
	MODS_CHECK_EQ(scaled("{ {aaaa} 4 -1.5 {bbbb} 4 9999999.999999 {_eof} }", {{1, "aaaa", 333}, {1, "bbbb", 100000}}),
	              "{ {aaaa} 4 -0.499500 {bbbb} 4 999999999.999900 {_eof} }");
}

MODS_TEST(scale_errors)
{
	const auto fails = [](const std::string& text, const std::vector<ScaleValue>& v) {
		std::string out, error;
		return !apply_scale(text, v, &out, &error) && !error.empty();
	};
	MODS_CHECK(fails(kParm, {{2, "fp99", 1500}}));
	MODS_CHECK(fails(kParm, {{4, "fp00", 1500}}));
	MODS_CHECK(fails("", {{1, "fp00", 1500}}));
	MODS_CHECK(fails("RARC", {{1, "fp00", 1500}}));
	MODS_CHECK(fails("{ {fp00} 4 1.0", {{1, "fp00", 1500}}));      // ends inside a group
	MODS_CHECK(fails("{ {fp00} 4 1e5 {_eof} }", {{1, "fp00", 1500}}));
	MODS_CHECK(fails("{ {fp00} 4 12345678 {_eof} }", {{1, "fp00", 1500}}));
}

MODS_TEST(scale_manifest)
{
	const Manifest m = mf(R"([{"files":["archives/a.szs/x.txt"],"values":{"10":{"fp01":2},"2":{"fp24":2,"fp00":1.5}}}])");
	MODS_CHECK(m.issues.empty());
	MODS_CHECK_EQ(m.scaled.size(), (size_t)1);
	MODS_CHECK_EQ(scale_rule_text(m.scaled.at(0).values), "mppm-scale-v1\n2 fp00 1500\n2 fp24 2000\n10 fp01 2000\n");
	for (const char* bad : {"[]", "{}", R"([{"files":[],"values":{"2":{"fp00":2}}}])", R"([{"files":["a"],"values":{}}])",
	                        R"([{"files":["a"],"values":{"0":{"fp00":2}}}])", R"([{"files":["a"],"values":{"02":{"fp00":2}}}])",
	                        R"([{"files":["a"],"values":{"2":{"fp0":2}}}])", R"([{"files":["a"],"values":{"2":{"fp00":0}}}])",
	                        R"([{"files":["a"],"values":{"2":{"fp00":-1}}}])", R"([{"files":["a"],"values":{"2":{"fp00":101}}}])",
	                        R"([{"files":["a"],"values":{"2":{"fp00":1.2345}}}])", R"([{"files":["a"],"values":{"2":{"fp00":"2"}}}])",
	                        R"([{"files":[1],"values":{"2":{"fp00":2}}}])"}) {
		if (mf(bad).issues.empty()) mods_test::fail(__FILE__, __LINE__, std::string("accepted: ") + bad);
	}
}

MODS_TEST(scale_conflict_is_on_top)
{
	const std::vector<Conflict> c = find_conflicts({{"files", {"/a.szs:x"}, {}}, {"scales", {"/a.szs:x"}, {"/a.szs:x"}}});
	MODS_CHECK(c.size() == 1 && c[0].winner == "scales" && c[0].onTop);
	const std::vector<Conflict> d = find_conflicts({{"scales", {"/a.szs:x"}, {"/a.szs:x"}}, {"files", {"/a.szs:x"}, {}}});
	MODS_CHECK(d.size() == 1 && d[0].winner == "files" && !d[0].onTop);
}

MODS_TEST(hard_mode_rules)
{
	ScanOptions o;
	o.bundledDir      = MPPM_BUNDLED_MODS_DIR;
	const FullScan f  = scan_dir(fs::temp_directory_path() / "p2mods_no_such_folder", "0.1.0", o);
	const auto it     = std::find_if(f.scan.mods.begin(), f.scan.mods.end(), [](const ModInfo& m) { return m.id == "hard-mode"; });
	MODS_CHECK(it != f.scan.mods.end());
	if (it == f.scan.mods.end()) return;
	MODS_CHECK(it->valid && !it->enabled && f.scan.enabledValid == 0);
	const auto& files = f.files[(size_t)(it - f.scan.mods.begin())];
	MODS_CHECK(!files.empty());
	for (const FileRec& r : files) {
		MODS_CHECK(!r.scale.empty() && r.archivePath == "/enemy/parm/enemyparms.szs"); // ships no file at all
		for (const ScaleValue& v : r.scale) MODS_CHECK_EQ(v.milli, v.id == "fp24" ? 2000u : 1500u);
		// Not creatures that fight: a scaled fuse, egg or posy would break more than it toughens.
		for (const char* never : {"bomb/", "egg/", "pelplant/", "pom/", "rock/", "stone/", "hiba/", "gashiba/", "elechiba/", "qurione/"}) {
			MODS_CHECK(r.innerPath.rfind(never, 0) != 0);
		}
	}
}
