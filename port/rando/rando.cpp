// Seeded randomizer (docs/RANDOMIZER.md): the game side. Picks the run's settings (flag,
// environment or the GAMEPLAY > Randomizer settings), reads the story caves from the disc through
// the DVD layer (so enabled mods count), runs the pure randomizer (port/rando/pure/) and serves the
// changed caveinfo files through Aurora's overlay, next to the mods' files.
#include "p2_rando.h"

#include "p2_data_dir.hpp"
#include "p2_mods.hpp"

#include "../mods/overlay.hpp"
#include "pure/prng.hpp"
#include "pure/rando.hpp"

#include <mppm/launcher.hpp>

#include <aurora/dvd.h>
#include <dolphin/dvd.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {

namespace rp = mppm::rando;

constexpr const char* kStages   = "/user/Abe/stages.txt";
constexpr const char* kCaveDir  = "/user/Mukki/mapunits/caveinfo/";
constexpr const char* kUnitDir  = "/user/Mukki/mapunits/units/";
constexpr const char* kArcDir   = "/user/Mukki/mapunits/arc/";
constexpr uint32_t kMaxDiscFile = 16u << 20; // these are small text files and unit archives

struct Flags {
	bool given = false;  // --rando / MPPM_RANDO decides this run
	std::string value;   // the permalink, or "0"/"off"
};
Flags sFlags;

bool sPrepared = false;
bool sApplied  = false;
bool sRace     = false; // a race was on at p2_rando_prepare
std::optional<mppm::rando::Config> sConfig; // from p2_rando_prepare
bool sOn      = false;
bool sOnions  = false;
std::string sPermalink;
std::string sSpoilerPath;

std::optional<std::vector<uint8_t>> read_disc(const std::string& path)
{
	DVDFileInfo fi{};
	if (!DVDOpen(path.c_str(), &fi)) return std::nullopt;
	const uint32_t len = fi.length;
	if (len > kMaxDiscFile) {
		DVDClose(&fi);
		return std::nullopt;
	}
	std::vector<uint8_t> bytes(len);
	const s32 got = len == 0 ? 0 : DVDReadPrio(&fi, bytes.data(), static_cast<s32>(len), 0, 2);
	DVDClose(&fi);
	if (got < static_cast<s32>(len)) return std::nullopt;
	return bytes;
}

std::optional<std::string> read_text(const std::string& path)
{
	auto bytes = read_disc(path);
	if (!bytes) return std::nullopt;
	std::string text(bytes->begin(), bytes->end());
	// RamStream stops at a NUL: so does the tokenizer, but keep the text the game would see.
	if (const size_t nul = text.find('\0'); nul != std::string::npos) text.resize(nul);
	return text;
}

bool off_word(const std::string& v)
{
	return v.empty() || v == "0" || v == "off" || v == "false";
}

uint64_t random_seed()
{
	std::random_device rd;
	uint64_t s = (static_cast<uint64_t>(rd()) << 32) ^ rd();
	s ^= static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
	return rp::SplitMix64(s).next(); // mixes the clock in
}

// The run's config, or nullopt when the randomizer is off (with the reason logged when it is
// not simply turned off).
std::optional<rp::Config> pick_config()
{
	std::string why;
	const mppm::launcher::RandoSettings s = mppm::launcher::rando_settings();
	if (sFlags.given && s.race) {
		std::fprintf(stderr, "mppm: rando: --rando/MPPM_RANDO ignored: a race is on\n");
	} else if (sFlags.given) {
		if (off_word(sFlags.value)) return std::nullopt;
		auto c = rp::decode_permalink(sFlags.value, &why);
		if (!c) std::fprintf(stderr, "mppm: rando: off: the permalink from --rando/MPPM_RANDO %s\n", why.c_str());
		return c;
	}
	if (!s.enabled) return std::nullopt;
	if (!s.permalink.empty()) {
		auto c = rp::decode_permalink(s.permalink, &why);
		if (!c) std::fprintf(stderr, "mppm: rando: off: the permalink in the settings %s\n", why.c_str());
		return c;
	}
	rp::Config c;
	c.options = {s.treasures, s.layouts, s.onions};
	if (!c.options.treasures && !c.options.layouts && !c.options.onions) {
		std::fprintf(stderr, "mppm: rando: off: every randomizer option is off\n");
		return std::nullopt;
	}
	if (auto seed = rp::seed_from_text(s.seed)) {
		c.seed = *seed;
	} else {
		c.seed = random_seed();
		mppm::launcher::rando_store_seed(std::to_string(c.seed)); // the next start plays the same game
	}
	return c;
}

void write_spoiler(const std::string& permalink, const std::string& text)
{
	const std::string& base = mppm::data_dir_utf8();
	if (base.empty()) return;
	const std::string dir = base + "randomizer";
	SDL_CreateDirectory(dir.c_str());
#ifdef _WIN32
	const std::string path = dir + "\\spoiler-" + permalink + ".txt";
#else
	const std::string path = dir + "/spoiler-" + permalink + ".txt";
#endif
	SDL_IOStream* io = SDL_IOFromFile(path.c_str(), "wb");
	if (io == nullptr) {
		std::fprintf(stderr, "mppm: rando: could not write the spoiler log %s\n", path.c_str());
		return;
	}
	const bool ok = SDL_WriteIO(io, text.data(), text.size()) == text.size();
	if (SDL_CloseIO(io) && ok) sSpoilerPath = path;
}

} // namespace

extern "C" void p2_rando_init(int argc, char** argv)
{
	for (int i = 1; i < argc; i++) {
		const char* a = argv[i];
		if (a == nullptr) continue;
		if (std::strcmp(a, "--rando") == 0 && i + 1 < argc && argv[i + 1] != nullptr) {
			sFlags = {true, argv[++i]};
			return;
		}
		if (std::strncmp(a, "--rando=", 8) == 0) {
			sFlags = {true, a + 8};
			return;
		}
	}
	if (const char* env = std::getenv("MPPM_RANDO"); env != nullptr && env[0] != '\0') sFlags = {true, env};
}

extern "C" void p2_rando_prepare(void)
{
	if (sPrepared) return;
	sPrepared = true;
	sRace     = mppm::launcher::rando_settings().race;
	sConfig   = pick_config();
	// The content tag goes in before the mods' mount reports this run's content, so online peers and
	// a replay's content check see the randomizer from the first report on.
	if (sConfig) mppm::mods::set_extra_content("rando@" + rp::encode_permalink(*sConfig));
}

extern "C" int p2_rando_restart_pending(void)
{
	return sPrepared && sFlags.given && mppm::launcher::rando_settings().race != sRace ? 1 : 0;
}

extern "C" int p2_rando_apply(void)
{
	if (sApplied) return sOn ? 1 : 0;
	sApplied = true;
	p2_rando_prepare();
	if (!sConfig) return 0;
	const rp::Config* config    = &*sConfig;
	const std::string permalink = rp::encode_permalink(*config);
	// Every way out below leaves the game stock: take the tag back out of the content.
	struct Untag {
		bool keep = false;
		~Untag()
		{
			if (!keep) mppm::mods::set_extra_content("");
		}
	} untag;

	rp::Input in;
	std::string why;
	const auto stagesText = read_text(kStages);
	auto courses          = stagesText ? rp::parse_stages(*stagesText, &why) : std::nullopt;
	if (!courses) {
		std::fprintf(stderr, "mppm: rando: off: %s could not be read%s%s\n", kStages, why.empty() ? "" : ": ", why.c_str());
		return 0;
	}
	in.courses = std::move(*courses);
	for (int i = 0; const char* name = p2_enemy_info_name(i); i++) in.enemyNames.insert(name);
	std::set<std::string> unitLists;
	for (const rp::StageCave& cave : rp::story_caves(in.courses)) {
		if (in.caveinfo.count(cave.file)) continue;
		auto text = read_text(kCaveDir + cave.file);
		if (!text) {
			std::fprintf(stderr, "mppm: rando: off: %s%s could not be read\n", kCaveDir, cave.file.c_str());
			return 0;
		}
		if (config->options.layouts) {
			if (auto parsed = rp::parse_caveinfo(*text)) {
				for (size_t f = 0; f < parsed->floors.size(); f++) unitLists.insert(parsed->get(f, "f008"));
			}
		}
		in.caveinfo.emplace(cave.file, std::move(*text));
	}
	// What each floor's unit list offers (spawn points, alcoves, water). A list that cannot be read
	// stays unknown, and its floor keeps its layout.
	for (const std::string& list : unitLists) {
		auto text = read_text(kUnitDir + list);
		if (!text) continue;
		in.unitSets[list] = rp::unit_set_info(*text, [](const std::string& folder) {
			return read_disc(std::string(kArcDir) + folder + "/texts.szs");
		});
	}

	auto result = rp::randomize(in, *config, &why);
	if (!result) {
		std::fprintf(stderr, "mppm: rando: off: %s (permalink %s)\n", why.c_str(), permalink.c_str());
		return 0;
	}

	std::vector<mppm::mods::ExtraFile> files;
	const auto free_all = [&files] {
		for (const mppm::mods::ExtraFile& f : files) mppm::mods::overlay::free_blob(const_cast<mppm::mods::overlay::Blob*>(f.blob));
	};
	for (const auto& [name, text] : result->files) {
		auto* blob = new mppm::mods::overlay::Blob; // once served, lives for the process, like the mods' blobs
		uint8_t* p = mppm::mods::overlay::alloc_blob(text.size(), blob);
		if (p == nullptr) {
			delete blob;
			free_all();
			std::fprintf(stderr, "mppm: rando: off: out of memory\n");
			return 0;
		}
		std::memcpy(p, text.data(), text.size());
		files.push_back({kCaveDir + name, blob});
	}
	std::vector<std::string> failed;
	if (!files.empty() && !mppm::mods::register_extra_files(files, &failed)) {
		// register_extra_files put the previous set back: a half-changed game would break the pools.
		free_all();
		for (const std::string& f : failed) std::fprintf(stderr, "mppm: rando: the overlay refused %s\n", f.c_str());
		std::fprintf(stderr, "mppm: rando: off: the changed caves could not be served\n");
		return 0;
	}

	untag.keep = true;
	sOn        = true;
	sOnions    = result->onionsSwapped;
	sPermalink = permalink;
	write_spoiler(permalink, result->spoiler);
	size_t moved = 0;
	for (const auto& [to, from] : result->layoutFrom) moved += !(to == from);
	std::fprintf(stderr, "mppm: rando: on, permalink %s: %zu cave files changed, %zu layouts moved%s, spoiler %s\n",
	             permalink.c_str(), result->files.size(), moved, sOnions ? ", yellow and blue Onions swapped (experimental)" : "",
	             sSpoilerPath.empty() ? "not written" : sSpoilerPath.c_str());
	return 1;
}

extern "C" const char* p2_rando_permalink(void) { return sPermalink.c_str(); }

extern "C" const char* p2_rando_spoiler_path(void) { return sSpoilerPath.c_str(); }

extern "C" int p2_rando_onyon_index(int index, int afterBoot)
{
	if (!sOnions || afterBoot) return index;
	if (index == 0) return 2; // blue -> yellow
	if (index == 2) return 0; // yellow -> blue
	return index;
}

extern "C" int p2_rando_wild_piki_color(int color)
{
	if (!sOnions) return color;
	if (color == 0) return 2; // Blue -> Yellow
	if (color == 2) return 0; // Yellow -> Blue
	return color;
}
