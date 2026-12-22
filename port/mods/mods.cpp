// Data-mod overlay, milestone M5.2 (docs/ONLINE_MULTIPLAYER.md 7a and 7b): flags, the mount
// sequence (design section 3) and the C++ view for the launcher (p2_mods.hpp). The pure parts
// (manifest, load order, paths, validators, set serialization) are in port/mods/pure/.
//
// With mods off, no mods folder, no load_order.txt or nothing enabled, nothing is registered with
// Aurora and nothing is logged (unless the folder came from --mods-dir / MPPM_MODS_DIR: one
// "none on" line), and p2_net_set_content gets the stock content.
#include "p2_mods.h"
#include "p2_data_dir.hpp"
#include "p2_mods.hpp"
#include "p2_net.h"
#include "p2_vs_arenas.h"

#include "../launcher/branding.hpp"
#include "archive.hpp"
#include "overlay.hpp"
#include "pure/arenas.hpp"
#include "pure/modset.hpp"
#include "pure/load_order.hpp"
#include "pure/paths.hpp"
#include "pure/sha256.hpp"

#include <aurora/dvd.h>
#include <dolphin/dvd.h>
#include <mppm_version.h> // generated at configure time (CMakeLists.txt)
#if defined(__ANDROID__)
#include <mppm_bundled_mods.h> // generated at configure time: the files below res/mods
#endif
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

using mppm::mods::Hash;
using mppm::mods::Issue;
using mppm::mods::ModInfo;
using mppm::mods::Severity;
namespace pure = mppm::mods::pure;

struct Flags {
	bool off      = false;   // --no-mods / MPPM_NO_MODS=1
	bool explicit_ = false;  // the folder came from --mods-dir / MPPM_MODS_DIR
	std::string dir;         // that folder
};
Flags sFlags;

std::once_flag sDirOnce;
std::string sDir;

std::once_flag sBundledOnce;
fs::path sBundledDir;

bool sMountRan = false;
int sCount     = 0;
Hash sModsHash{};
std::string sList;
mppm::mods::Mounted sMounted;
std::vector<pure::Arena> sArenas;  // the mounted Battle arenas; sArenaViews points into it
std::vector<P2VsArena> sArenaViews;

std::mutex sContentMutex;
bool sContentDone = false;
Hash sContent{};

// The loose files last registered with Aurora (the mods' winners), so other host code can add its
// own files later without dropping them (register_extra_files): aurora_dvd_overlay_files replaces
// the whole set on every call.
struct Registered {
	std::string name;
	void* blob = nullptr;
	size_t size = 0;
};
std::vector<Registered> sRegistered;
std::mutex sExtraMutex;
std::string sExtraTag; // extra content of this run (the randomizer's permalink), "" for none

// Folds the extra content into a hash: SHA-256("mppm-extra-v1" || hash || tag). Unchanged without it.
Hash fold_extra(const Hash& h)
{
	std::string tag;
	{
		std::lock_guard<std::mutex> lock(sExtraMutex);
		tag = sExtraTag;
	}
	if (tag.empty()) return h;
	std::string bytes = "mppm-extra-v1";
	bytes.append(reinterpret_cast<const char*>(h.data()), h.size());
	bytes += tag;
	return pure::Sha256::of(bytes.data(), bytes.size());
}

bool env_on(const char* name)
{
	const char* v = std::getenv(name);
	return v != nullptr && std::strcmp(v, "1") == 0;
}

const char* sev_word(Severity s) { return s == Severity::Error ? "error" : "warning"; }

void log_issue(const std::string& id, const Issue& issue)
{
	std::fprintf(stderr, "mppm: mods: %s %s: %s: %s\n", sev_word(issue.severity), id.c_str(),
	             issue.path.empty() ? "-" : issue.path.c_str(), issue.message.c_str());
}

// Marks a mod failed at the mount (disc-dependent or read problem) and logs the reason.
void fail_mod(ModInfo& mod, std::string path, std::string message)
{
	Issue issue{Severity::Error, std::move(path), std::move(message)};
	log_issue(mod.id, issue);
	mod.issues.push_back(std::move(issue));
	mod.valid = false;
}

std::string sReportedList; // sList plus the extra content's tag, as last reported (p2_mods_list)

// Reports this run's content to the net layer (session checks, replay headers): the mods' hash and
// list, with the extra content (the randomizer's permalink) folded in.
void report_content(const Hash& mods, const std::string& list)
{
	std::string tag;
	{
		std::lock_guard<std::mutex> lock(sExtraMutex);
		tag = sExtraTag;
	}
	sReportedList = list;
	if (!tag.empty()) sReportedList += (sReportedList.empty() ? "" : ",") + tag;
	const Hash h = fold_extra(mods);
	p2_net_set_content(h.data(), sReportedList.c_str());
}

void report_stock() { report_content(Hash{}, ""); }

fs::path path_from_utf8(const std::string& s)
{
	return fs::path(std::u8string(s.begin(), s.end()));
}

#if defined(__ANDROID__)
// Writes one file and flushes it to the disk.
bool write_file(const fs::path& path, const std::string& bytes)
{
	std::error_code ec;
	fs::create_directories(path.parent_path(), ec);
	FILE* f = pure::open_file(path, "wb");
	if (f == nullptr) return false;
	bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
	ok      = std::fflush(f) == 0 && ok;
	ok      = fsync(fileno(f)) == 0 && ok;
	return std::fclose(f) == 0 && ok;
}

// Whether `dir` holds exactly `files` (path below the mod's folder -> bytes).
bool same_files(const fs::path& dir, const std::map<std::string, std::string>& files)
{
	std::error_code ec;
	size_t found = 0;
	for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
		std::error_code ec2;
		const fs::file_status st = it->symlink_status(ec2);
		if (fs::is_directory(st)) continue;
		if (!fs::is_regular_file(st)) return false;
		found++;
	}
	if (ec || found != files.size()) return false;
	for (const auto& [rel, bytes] : files) {
		std::string have;
		if (!pure::read_file(dir / rel, pure::kMaxFileBytes, &have) || have != bytes) return false;
	}
	return true;
}

// The APK's assets are no file system paths, so the bundled mods are copied to <data>/bundled_mods/.
// A mod that differs is written whole to a folder beside it and then swapped in, so a full disk or a
// killed app never leaves a mix of two versions. Mods this version no longer has are removed.
fs::path unpack_bundled_mods()
{
	if (mppm::data_dir_utf8().empty()) return {};
	const char* base = SDL_GetBasePath();
	const std::string from = std::string(base != nullptr ? base : "") + "res/mods/";
	const fs::path to = path_from_utf8(mppm::data_dir_utf8()) / "bundled_mods";
	std::map<std::string, std::vector<std::string>> mods; // id -> paths below its folder
	for (const char* const* rel = kMppmBundledModFiles; *rel != nullptr; rel++) {
		const std::string name = *rel;
		const size_t slash = name.find('/');
		if (slash != std::string::npos) mods[name.substr(0, slash)].push_back(name.substr(slash + 1));
	}
	std::error_code ec;
	for (const auto& [id, paths] : mods) {
		std::map<std::string, std::string> files;
		bool ok = true;
		for (const std::string& rel : paths) {
			size_t size = 0;
			void* data  = SDL_LoadFile((from + id + "/" + rel).c_str(), &size);
			if (data == nullptr) {
				ok = false;
				break;
			}
			files[rel].assign(static_cast<const char*>(data), size);
			SDL_free(data);
		}
		if (ok && same_files(to / id, files)) continue;
		const fs::path stage = to / (".stage-" + id);
		fs::remove_all(stage, ec);
		for (const auto& [rel, bytes] : files) ok = ok && write_file(stage / rel, bytes);
		if (ok) {
			fs::remove_all(to / id, ec);
			fs::rename(stage, to / id, ec);
			ok = !ec;
		}
		if (!ok) std::fprintf(stderr, "mppm: mods: bundled mod %s could not be unpacked\n", id.c_str());
	}
	std::vector<fs::path> old; // removed mods and unfinished .stage- folders
	for (fs::directory_iterator it(to, ec), end; !ec && it != end; it.increment(ec)) {
		if (!mods.count(it->path().filename().string())) old.push_back(it->path());
	}
	for (const fs::path& p : old) fs::remove_all(p, ec);
	return to;
}
#endif

// The mods that come with Moonsprout: res/mods/ beside the launcher's other resources. Resolved on
// first call (main thread). They are found with --mods-dir too, and not with --no-mods.
const fs::path& bundled_dir()
{
	std::call_once(sBundledOnce, [] {
		if (sFlags.off) return;
#if defined(__ANDROID__)
		sBundledDir = unpack_bundled_mods();
#else
		if (const char* base = SDL_GetBasePath(); base != nullptr && base[0] != '\0') {
			sBundledDir = path_from_utf8(base) / "res" / "mods";
		}
#endif
	});
	return sBundledDir;
}

// One winning file of the mounted set.
struct Winner {
	size_t mod;  // index into scan.mods
	size_t file; // index into files[mod]
};

using Blobs = std::map<std::pair<size_t, size_t>, mppm::mods::overlay::Blob*>;

// The text of a scaled file: its rule applied to the file below it, which is the same file of the
// nearest mod before it in `set` (load order), else the one in the archive as the game would read it.
bool scaled_text(const pure::FullScan& full, const std::vector<size_t>& set, const Winner& w,
                 mppm::mods::archive::Reader& reader, const Blobs& blobs, std::string* out, std::string* why)
{
	const pure::FileRec& f = full.files[w.mod][w.file];
	std::string base;
	bool have           = false;
	const auto replaces = [&](size_t mi) { // the mod gives the whole archive
		const auto& keys = full.scan.mods[mi].keys;
		return std::binary_search(keys.begin(), keys.end(), f.archivePath);
	};
	auto at = std::find(set.begin(), set.end(), w.mod);
	while (!have && at != set.begin() && !replaces(*at)) {
		const size_t mi = *--at;
		for (size_t fi = 0; fi < full.files[mi].size() && !have; fi++) {
			const pure::FileRec& below = full.files[mi][fi];
			if (below.key != f.key) continue;
			if (!below.scale.empty()) {
				if (!scaled_text(full, set, {mi, fi}, reader, blobs, &base, why)) return false;
			} else {
				const auto blob = blobs.find({mi, fi});
				if (blob == blobs.end()) break; // not reached: every file of the set was read
				base.assign(reinterpret_cast<const char*>(blob->second->data), blob->second->size);
			}
			have = true;
		}
	}
	if (!have) {
		std::vector<uint8_t> bytes;
		*why = reader.read(f.archivePath, f.innerPath, bytes);
		if (!why->empty()) return false;
		base.assign(bytes.begin(), bytes.end());
	}
	return pure::apply_scale(base, f.scale, out, why);
}

} // namespace

// ---- C interface ---------------------------------------------------------------------------

extern "C" void p2_mods_init(int argc, char** argv)
{
	bool flagOff = false, flagDir = false;
	std::string dir;
	for (int i = 1; i < argc; i++) {
		const char* a = argv[i];
		if (a == nullptr) continue;
		if (std::strcmp(a, "--no-mods") == 0) {
			flagOff = true;
		} else if (std::strcmp(a, "--mods-dir") == 0 && i + 1 < argc && argv[i + 1] != nullptr) {
			flagDir = true;
			dir     = argv[++i];
		} else if (std::strncmp(a, "--mods-dir=", 11) == 0) {
			flagDir = true;
			dir     = a + 11;
		}
	}
	if (flagOff) {
		sFlags.off = true;
	} else if (flagDir) {
		sFlags.explicit_ = true;
		sFlags.dir       = dir;
	} else if (env_on("MPPM_NO_MODS")) {
		sFlags.off = true;
	} else if (const char* env = SDL_getenv("MPPM_MODS_DIR"); env != nullptr && env[0] != '\0') {
		sFlags.explicit_ = true;
		sFlags.dir       = env;
	}
}

extern "C" const char* p2_mods_dir(void)
{
	std::call_once(sDirOnce, [] {
		if (sFlags.off) return;
		if (sFlags.explicit_) {
			sDir = sFlags.dir;
			return;
		}
		// The launcher's data folder (<userdir>), so the mods folder always sits beside its settings.
		if (!mppm::data_dir_utf8().empty()) {
			sDir = mppm::data_dir_utf8() + "mods";
		}
	});
	return sDir.c_str();
}

extern "C" int p2_mods_mount(void)
{
	if (sMountRan) return sCount;
	sMountRan     = true;
	sMounted.ran  = true;
	const std::string dir = p2_mods_dir();
	if (dir.empty()) {
		sMounted.scan.off = sFlags.off;
		report_stock();
		return 0;
	}
	const auto noneOn = [&](bool always) {
		if (always || sFlags.explicit_) std::fprintf(stderr, "mppm: mods: folder %s: none on\n", dir.c_str());
		report_stock();
		return 0;
	};
	std::error_code ec;
	const fs::path dirPath = path_from_utf8(dir);
	if (!fs::is_directory(dirPath, ec) || !fs::exists(fs::symlink_status(dirPath / "load_order.txt", ec))) {
		sMounted.scan.dir    = dirPath;
		sMounted.scan.exists = fs::is_directory(dirPath, ec);
		return noneOn(false);
	}

	pure::FullScan full = pure::scan_dir(dirPath, MPPM_VERSION_STRING, pure::ScanOptions{false, false, bundled_dir()});
	mppm::mods::Scan& scan = full.scan;
	sMounted.folderHash = scan.modsHash; // before any disc-dependent drop (restart rule, Mods window)
	bool anyEnabled = false;
	for (const ModInfo& m : scan.mods) anyEnabled = anyEnabled || m.enabled;
	if (!anyEnabled) {
		sMounted.scan = std::move(scan);
		return noneOn(false);
	}

	// The scan's findings for this run: folder issues, then each enabled mod's issues.
	for (const Issue& i : scan.issues) log_issue("-", i);
	for (const ModInfo& m : scan.mods) {
		if (!m.enabled) continue;
		for (const Issue& i : m.issues) log_issue(m.id, i);
		if (m.present && !m.valid) std::fprintf(stderr, "mppm: mods: skipped %s (errors above)\n", m.id.c_str());
	}
	// Mods that are not on: only a folder that can never load and a listed folder that is gone.
	for (const auto& [id, issue] : pure::off_notices(scan)) log_issue(id, issue);

	// Blobs per (mod, file), read once. The final winners' blobs are never freed (Aurora and the
	// archive registry keep them); the rest (overridden or failed mods) are freed once the set settles.
	Blobs blobs;
	bool registered = false;
	bool done       = false;
	std::vector<Winner> loose, inner;
	// Every round that does not finish fails at least one mod of the set (and a failed mod never
	// comes back), so this ends after at most one round per mod plus the last: the cap is only a
	// guard. Each round checks the current winner of every key; when it fails, the next mod with that
	// key wins the next round.
	const size_t maxRounds = scan.mods.size() + 1;
	for (size_t round = 0; round < maxRounds && !done; round++) {
		std::vector<size_t> set;
		for (size_t i = 0; i < scan.mods.size(); i++) {
			const ModInfo& m = scan.mods[i];
			if (m.enabled && m.present && m.valid) set.push_back(i);
		}
		std::vector<bool> failed(scan.mods.size(), false);

		// Read and re-hash every listed file of the set.
		for (const size_t mi : set) {
			for (size_t fi = 0; fi < full.files[mi].size() && !failed[mi]; fi++) {
				const pure::FileRec& f = full.files[mi][fi];
				if (blobs.count({mi, fi}) || !f.scale.empty()) continue; // scaled files are made below
				std::string bytes;
				if (!pure::read_file(f.path, f.archive ? pure::kMaxInnerFileBytes : pure::kMaxFileBytes, &bytes) ||
				    bytes.size() != f.size || pure::Sha256::of(bytes.data(), bytes.size()) != f.sha) {
					fail_mod(scan.mods[mi], f.entry, "The file changed while the game was starting.");
					failed[mi] = true;
					break;
				}
				auto* blob = new mppm::mods::overlay::Blob;
				uint8_t* p = mppm::mods::overlay::alloc_blob(f.size, blob);
				if (p == nullptr) {
					delete blob;
					fail_mod(scan.mods[mi], f.entry, "Out of memory while loading the file.");
					failed[mi] = true;
					break;
				}
				if (f.size != 0) std::memcpy(p, bytes.data(), f.size);
				blobs[{mi, fi}] = blob;
			}
		}
		bool anyFailed = false;
		for (const size_t mi : set) anyFailed = anyFailed || failed[mi];
		if (anyFailed) {
			for (const size_t mi : set) {
				if (failed[mi]) std::fprintf(stderr, "mppm: mods: skipped %s (errors above)\n", scan.mods[mi].id.c_str());
			}
			continue;
		}

		// Winners: last wins per key, and a whole-archive replacement beats the inner files of that
		// archive from mods before it (pure::pick_winners, README 5).
		std::vector<pure::KeyedMod> keyed;
		for (const size_t mi : set) keyed.push_back({scan.mods[mi].id, scan.mods[mi].keys, scan.mods[mi].scaledKeys});
		loose.clear();
		inner.clear();
		for (const auto& [key, k] : pure::pick_winners(keyed)) {
			const size_t mi = set[k];
			for (size_t fi = 0; fi < full.files[mi].size(); fi++) {
				if (full.files[mi][fi].key != key) continue;
				(full.files[mi][fi].archive ? inner : loose).push_back({mi, fi});
				break;
			}
		}

		// Loose files to Aurora.
		if (!loose.empty() || registered) {
			// Register each file under the disc's own spelling when the disc has it. Keys are lower
			// case, and Aurora gives a replaced FST entry the overlay's name; JKRFileCache::findFile
			// compares DVDReadDir names case-sensitively, so "/audiores/psound.aaf" would hide
			// /AudioRes/PSound.aaf from JKRGetResource and fail the boot.
			std::vector<std::string> names;
			names.reserve(loose.size());
			for (const Winner& w : loose) {
				const pure::FileRec& f = full.files[w.mod][w.file];
				std::string name       = f.key;
				const s32 entry        = DVDConvertPathToEntrynum(f.key.c_str());
				char discPath[512];
				if (entry >= 0 && DVDConvertEntrynumToPath(entry, discPath, sizeof(discPath))
				    && pure::ascii_lower(discPath) == f.key) {
					name = discPath;
				}
				names.push_back(std::move(name));
			}
			std::vector<AuroraOverlayFile> files;
			for (size_t k = 0; k < loose.size(); k++) {
				const Winner& w        = loose[k];
				const pure::FileRec& f = full.files[w.mod][w.file];
				files.push_back({names[k].c_str(), blobs[{w.mod, w.file}], (size_t)f.size});
			}
			std::vector<s32> entryNums(files.size(), -1);
			if (!files.empty()) mppm::mods::overlay::install_callbacks();
			aurora_dvd_overlay_files(files.empty() ? nullptr : files.data(), files.size(),
			                         files.empty() ? nullptr : entryNums.data());
			registered = true;
			sRegistered.clear();
			for (size_t k = 0; k < files.size(); k++) {
				if (entryNums[k] >= 0) sRegistered.push_back({names[k], files[k].userData, files[k].size});
			}
			for (size_t k = 0; k < loose.size(); k++) {
				if (entryNums[k] >= 0) continue;
				ModInfo& m = scan.mods[loose[k].mod];
				fail_mod(m, full.files[loose[k].mod][loose[k].file].entry,
				         "The game could not use this path: a folder on the disc has that name.");
				failed[loose[k].mod] = true;
			}
		}

		// Archive overrides.
		std::vector<mppm::mods::archive::Entry> entries;
		mppm::mods::archive::Reader reader; // after the loose overlay, so a replaced archive is the base
		bool scaledOk = true;
		for (const Winner& w : inner) {
			if (full.files[w.mod][w.file].scale.empty()) continue;
			std::string text, why;
			auto* blob = new mppm::mods::overlay::Blob;
			uint8_t* p = nullptr;
			if (scaled_text(full, set, w, reader, blobs, &text, &why)) {
				p = mppm::mods::overlay::alloc_blob(text.size(), blob);
				if (p == nullptr) why = "Out of memory while loading the file.";
			}
			if (p == nullptr) {
				delete blob;
				fail_mod(scan.mods[w.mod], full.files[w.mod][w.file].entry, why);
				failed[w.mod] = true;
				scaledOk      = false;
				continue;
			}
			std::memcpy(p, text.data(), text.size());
			auto*& slot = blobs[{w.mod, w.file}]; // made again each round: the file below may have changed
			if (slot != nullptr) mppm::mods::overlay::free_blob(slot);
			slot = blob;
		}
		for (const Winner& w : inner) {
			if (!scaledOk) break;
			const pure::FileRec& f = full.files[w.mod][w.file];
			const auto* blob       = blobs[{w.mod, w.file}];
			entries.push_back({scan.mods[w.mod].id, f.archivePath, f.innerPath, blob->data, (uint32_t)blob->size});
		}
		if (!entries.empty()) {
			for (const auto& p : mppm::mods::archive::check(entries)) {
				if (p.entry >= inner.size()) continue;
				const Winner& w = inner[p.entry];
				fail_mod(scan.mods[w.mod], full.files[w.mod][w.file].entry, p.message);
				failed[w.mod] = true;
			}
		}

		// Battle arenas: every file the list names must exist, on the disc or in a mod.
		sArenas.clear();
		sArenaViews.clear();
		for (const Winner& w : loose) {
			const pure::FileRec& f = full.files[w.mod][w.file];
			if (f.key != pure::kArenaListKey || failed[w.mod]) continue;
			const auto* list = blobs[{w.mod, w.file}];
			sArenas = pure::parse_arenas({reinterpret_cast<const char*>(list->data), (size_t)list->size}).arenas;
			for (const pure::Arena& a : sArenas) {
				for (const std::string& path : {pure::arena_cave_path(a), pure::arena_layout_path(a)}) {
					if (DVDConvertPathToEntrynum(path.c_str()) >= 0) continue;
					fail_mod(scan.mods[w.mod], f.entry, "The arena " + a.name + " needs the file " + path + ", which does not exist.");
					failed[w.mod] = true;
				}
			}
		}
		for (const pure::Arena& a : sArenas) {
			const std::string picture = pure::ascii_lower(pure::arena_picture_path(a));
			const void* data          = nullptr;
			for (const Winner& w : loose) {
				if (!picture.empty() && full.files[w.mod][w.file].key == picture) data = blobs[{w.mod, w.file}]->data;
			}
			sArenaViews.push_back({a.name.c_str(), a.cave.c_str(), a.layout.c_str(), data, a.spicy, a.bitter, a.marbles, a.seconds});
		}

		anyFailed = false;
		for (const size_t mi : set) {
			if (!failed[mi]) continue;
			anyFailed = true;
			std::fprintf(stderr, "mppm: mods: skipped %s (errors above)\n", scan.mods[mi].id.c_str());
		}
		if (anyFailed) continue;
		if (!entries.empty()) mppm::mods::archive::install(entries);
		done = true;
	}
	if (!done) {
		// Cannot happen (see the loop); mount nothing rather than a set that was never checked.
		std::fprintf(stderr, "mppm: mods: the mod set did not settle; no mod is used\n");
		for (ModInfo& m : scan.mods) {
			if (m.enabled && m.present && m.valid) fail_mod(m, "", "The mod set did not settle while the game was starting.");
		}
		if (registered) aurora_dvd_overlay_files(nullptr, 0, nullptr);
		sRegistered.clear();
		sArenas.clear();
		sArenaViews.clear();
		loose.clear();
		inner.clear();
	}
	{
		std::set<std::pair<size_t, size_t>> kept;
		for (const Winner& w : loose) kept.insert({w.mod, w.file});
		for (const Winner& w : inner) kept.insert({w.mod, w.file});
		for (auto& [key, blob] : blobs) {
			if (!kept.count(key)) mppm::mods::overlay::free_blob(blob);
		}
		blobs.clear();
	}

	pure::finish_set(full);
	sMounted.scan = scan;
	sMounted.scan.arenas.clear(); // what the game has, which a failed mod does not change
	for (const pure::Arena& a : sArenas) sMounted.scan.arenas.push_back(a.name);
	if (scan.enabledValid == 0) return noneOn(true); // enabled mods failed: say so

	sCount    = scan.enabledValid;
	sModsHash = scan.modsHash;
	std::string names;
	for (const ModInfo& m : scan.mods) {
		if (!(m.enabled && m.present && m.valid)) continue;
		if (!sList.empty()) {
			sList += ',';
			names += ", ";
		}
		sList += m.id + "@" + m.version;
		names += m.id + "@" + m.version;
	}
	std::fprintf(stderr, "mppm: mods: folder %s: %d on (%s), %zu files, %zu archive files, %zu conflicts\n", dir.c_str(),
	             sCount, names.c_str(), loose.size(), inner.size(), scan.conflicts.size());
	for (const mppm::mods::Conflict& c : scan.conflicts) {
		std::string losers;
		for (const std::string& l : c.losers) losers += (losers.empty() ? "" : ", ") + l;
		const std::string whole = c.archiveMod.empty() ? "" : " (" + c.archiveMod + " replaces the whole archive)";
		const std::string onTop = c.onTop ? " (scales its numbers)" : "";
		std::fprintf(stderr, "mppm: mods: conflict %s: %s overrides %s%s%s\n", c.key.c_str(), c.winner.c_str(),
		             losers.c_str(), whole.c_str(), onTop.c_str());
	}
	uint8_t content[32];
	p2_mods_content_hash(content);
	Hash contentHash;
	std::memcpy(contentHash.data(), content, 32);
	std::fprintf(stderr, "mppm: mods: hash %s content %s\n", pure::hex_of(sModsHash).c_str(),
	             pure::hex_of(contentHash).c_str());
	report_content(sModsHash, sList);
	return sCount;
}

extern "C" int p2_mods_count(void) { return sCount; }

extern "C" void p2_mods_hash(uint8_t out[32]) { std::memcpy(out, sModsHash.data(), 32); }

extern "C" void p2_mods_content_hash(uint8_t out[32])
{
	std::lock_guard<std::mutex> lock(sContentMutex);
	if (!sContentDone) {
		const std::vector<uint8_t> none;
		const Hash h = fold_extra(pure::content_hash_of(p2_net_build_id(), sCount > 0 ? sMounted.scan.setBytes : none));
		if (!sMountRan) {
			std::memcpy(out, h.data(), 32); // before the mount: stock, not cached
			return;
		}
		sContent     = h;
		sContentDone = true;
	}
	std::memcpy(out, sContent.data(), 32);
}

extern "C" int p2_vs_arena_count(void) { return (int)sArenaViews.size(); }

extern "C" const P2VsArena* p2_vs_arena(int index)
{
	return index >= 0 && index < (int)sArenaViews.size() ? &sArenaViews[index] : nullptr;
}

extern "C" const char* p2_mods_list(void) { return sReportedList.c_str(); }

// ---- C++ view (p2_mods.hpp) ----------------------------------------------------------------

namespace mppm::mods {

ScanArgs scan_args()
{
	return ScanArgs{path_from_utf8(p2_mods_dir()), bundled_dir(), sFlags.off};
}

Scan scan(const ScanArgs& args)
{
	return pure::scan_dir(args.dir, MPPM_VERSION_STRING, pure::ScanOptions{args.off, true, args.bundledDir}).scan;
}

Scan scan() { return scan(scan_args()); }

const Mounted& mounted() { return sMounted; }

std::vector<std::string> arena_names()
{
	if (sMounted.ran) return sMounted.scan.arenas;
	const ScanArgs args = scan_args();
	pure::ScanOptions options;
	options.off        = args.off;
	options.readAll    = false;
	options.namesOnly  = true;
	options.bundledDir = args.bundledDir;
	return pure::scan_dir(args.dir, MPPM_VERSION_STRING, options).scan.arenas;
}

bool ensure_dir(std::string* error)
{
	const fs::path dir = path_from_utf8(p2_mods_dir());
	if (sFlags.off) {
		if (error) *error = "Mods are off for this run.";
		return false;
	}
	if (dir.empty()) {
		if (error) *error = "There is no data folder for mods.";
		return false;
	}
	std::error_code ec;
	fs::create_directories(dir, ec);
	if (ec || !fs::is_directory(dir, ec)) {
		if (error) *error = "Could not create the mods folder.";
		return false;
	}
	return true;
}

bool write_load_order(const std::vector<OrderEntry>& order, std::string* error)
{
	if (!ensure_dir(error)) return false;
	std::vector<OrderEntry> clean;
	for (const OrderEntry& e : order) {
		if (pure::valid_id(e.id)) clean.push_back(e); // never write a newline or other junk
	}
	const std::string text = pure::format_load_order(clean);
	const fs::path dir     = path_from_utf8(p2_mods_dir());
	const fs::path final_  = dir / "load_order.txt";
#if defined(_WIN32)
	const long pid = static_cast<long>(_getpid());
#else
	const long pid = static_cast<long>(getpid());
#endif
	const fs::path tmp     = dir / (".load_order.txt." + std::to_string(pid) + ".tmp");
	FILE* f = pure::open_file(tmp, "wb");
	if (f == nullptr) {
		if (error) *error = std::string("Could not write load_order.txt: ") + std::strerror(errno) + ".";
		return false;
	}
	bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
	ok      = std::fflush(f) == 0 && ok;
#if defined(_WIN32)
	ok      = _commit(_fileno(f)) == 0 && ok;
#else
	ok      = fsync(fileno(f)) == 0 && ok;
#endif
	ok      = std::fclose(f) == 0 && ok;
	std::error_code ec;
	if (ok) fs::rename(tmp, final_, ec);
	if (!ok || ec) {
		fs::remove(tmp, ec);
		if (error) *error = "Could not write load_order.txt.";
		return false;
	}
	return true;
}

Hash content_hash(const Scan& scan)
{
	return fold_extra(
	    pure::content_hash_of(p2_net_build_id(), scan.enabledValid > 0 ? scan.setBytes : std::vector<uint8_t>{}));
}

bool register_extra_files(const std::vector<ExtraFile>& extra, std::vector<std::string>* failed)
{
	if (!sMountRan) return false; // the mods' own set first (p2_mods_mount)
	for (const ExtraFile& e : extra) {
		if (e.blob == nullptr) return false;
	}
	std::set<std::string> taken;
	for (const ExtraFile& e : extra) taken.insert(pure::ascii_lower(e.path));
	std::vector<std::string> names; // owns the strings while Aurora copies them
	std::vector<AuroraOverlayFile> files;
	names.reserve(sRegistered.size() + extra.size());
	for (const Registered& r : sRegistered) {
		if (taken.count(pure::ascii_lower(r.name))) continue; // the extra file was made from this one
		names.push_back(r.name);
	}
	for (const ExtraFile& e : extra) {
		// The disc's own spelling, as for mods (JKRFileCache::findFile compares case-sensitively).
		std::string name = e.path;
		const s32 entry  = DVDConvertPathToEntrynum(e.path.c_str());
		char discPath[512];
		if (entry >= 0 && DVDConvertEntrynumToPath(entry, discPath, sizeof(discPath)) &&
		    pure::ascii_lower(discPath) == pure::ascii_lower(e.path)) {
			name = discPath;
		}
		names.push_back(std::move(name));
	}
	size_t k = 0;
	for (const Registered& r : sRegistered) {
		if (taken.count(pure::ascii_lower(r.name))) continue;
		files.push_back({names[k++].c_str(), r.blob, r.size});
	}
	for (const ExtraFile& e : extra) {
		files.push_back({names[k++].c_str(), const_cast<overlay::Blob*>(e.blob), static_cast<size_t>(e.blob->size)});
	}
	std::vector<s32> entryNums(files.size(), -1);
	if (!files.empty()) overlay::install_callbacks();
	aurora_dvd_overlay_files(files.empty() ? nullptr : files.data(), files.size(), files.empty() ? nullptr : entryNums.data());
	bool ok = true;
	std::vector<Registered> now;
	for (size_t i = 0; i < files.size(); i++) {
		if (entryNums[i] >= 0) {
			now.push_back({files[i].fileName, files[i].userData, files[i].size});
		} else {
			ok = false; // an extra file, or a mod file that was served before (then nothing changes)
			if (failed) failed->push_back(files[i].fileName);
		}
	}
	if (!ok) {
		// All or nothing: put the mods' own set back.
		std::vector<AuroraOverlayFile> before;
		for (const Registered& r : sRegistered) before.push_back({r.name.c_str(), r.blob, r.size});
		aurora_dvd_overlay_files(before.empty() ? nullptr : before.data(), before.size(), nullptr);
		return false;
	}
	sRegistered = std::move(now);
	return true;
}

void set_extra_content(const std::string& tag)
{
	{
		std::lock_guard<std::mutex> lock(sContentMutex);
		{
			std::lock_guard<std::mutex> extraLock(sExtraMutex);
			sExtraTag = tag;
		}
		sContentDone = false; // p2_mods_content_hash folds the tag in from now on
	}
	// Before the mount only the tag is set: the mount reports it with the mods (so a replay's content
	// check sees the randomizer from the start). After it, report again.
	if (sMountRan) report_content(sModsHash, sList);
}

std::string hex(const Hash& hash, size_t digits) { return pure::hex_of(hash, digits); }

std::string locked_reason()
{
	if (p2_net_harness()) return "Locked while a replay or harness session runs.";
	if (p2_net_active()) return "Locked during an online session.";
	if (sFlags.off) return "Mods are off for this run.";
	return "";
}

} // namespace mppm::mods
