// The mod browser's list: see mod_index.hpp.
#include "mod_index.hpp"

#include "manifest.hpp"
#include "paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <set>
#include <tuple>
#include <utility>

namespace mppm::mods::pure {

namespace {

using nlohmann::json;

bool digits_only(std::string_view s)
{
	return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

int compare_numbers(std::string_view a, std::string_view b)
{
	while (a.size() > 1 && a[0] == '0') a.remove_prefix(1);
	while (b.size() > 1 && b[0] == '0') b.remove_prefix(1);
	if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
	return a == b ? 0 : a < b ? -1 : 1;
}

std::string_view next_part(std::string_view& s, char separator)
{
	const size_t at             = s.find(separator);
	const std::string_view part = s.substr(0, at);
	s                           = at == std::string_view::npos ? std::string_view() : s.substr(at + 1);
	return part;
}

bool parse_hex(std::string_view text, Hash& out)
{
	if (text.size() != 64) return false;
	for (size_t i = 0; i < 64; i++) {
		const char c = text[i];
		const int v  = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
		if (v < 0) return false;
		out[i / 2] = static_cast<uint8_t>(i % 2 == 0 ? v << 4 : out[i / 2] | v);
	}
	return true;
}

// Reads an optional string. False when it has another type or is too long.
bool text_field(const json& entry, const char* key, size_t maxChars, std::string& out)
{
	const auto it = entry.find(key);
	if (it == entry.end()) return true;
	if (!it->is_string()) return false;
	out = strip_controls(it->get_ref<const std::string&>());
	return utf8_length(out) <= maxChars;
}

// The entry's problem, or "".
std::string read_entry(const json& entry, std::string_view buildVersion, bool local, IndexMod& mod)
{
	if (!entry.is_object()) return "it is not an object";
	const auto string_of = [&](const char* key) {
		const auto it = entry.find(key);
		return it != entry.end() && it->is_string() ? it->get<std::string>() : std::string();
	};
	const std::string id = string_of("id");
	// The id becomes a folder name, so it must not be a Windows device name either ("con").
	if (!valid_id(id) || !entry_key("files/" + id).ok) return "\"id\" is missing or not allowed";
	mod.id      = id;
	mod.version = string_of("version");
	if (!valid_semver(mod.version)) return "\"version\" must be a version like 1.0.0";
	if (!text_field(entry, "name", 64, mod.name)) return "\"name\" must be at most 64 characters";
	if (mod.name.empty()) mod.name = mod.id;
	if (!text_field(entry, "author", 64, mod.author)) return "\"author\" must be at most 64 characters";
	if (!text_field(entry, "description", 1024, mod.description)) return "\"description\" must be at most 1024 characters";
	if (entry.contains("mppm")) {
		Version3 need;
		mod.minMppm = string_of("mppm");
		if (!parse_min_mppm(mod.minMppm, &need)) return "\"mppm\" must look like >=0.1";
		const Version3 have = numeric_prefix(buildVersion);
		mod.compatible = std::tie(have.major, have.minor, have.patch) >= std::tie(need.major, need.minor, need.patch);
	}
	if (entry.contains("affects")) {
		const std::string affects = string_of("affects");
		if (affects != "gameplay" && affects != "cosmetic") return "\"affects\" must be \"gameplay\" or \"cosmetic\"";
		mod.cosmetic = affects == "cosmetic";
	}
	if (entry.contains("homepage")) {
		mod.homepage = string_of("homepage");
		if (!is_https_url(mod.homepage)) return "\"homepage\" must be an https address";
	}
	mod.download = string_of("download");
	const bool plain = !mod.download.empty() && strip_controls(mod.download) == mod.download && mod.download.size() <= 2048;
	if (!is_https_url(mod.download) && !(local && plain && mod.download.find("://") == std::string::npos)) {
		return "\"download\" must be an https address";
	}
	const auto size = entry.find("size");
	if (size == entry.end() || !size->is_number_unsigned() || size->get<uint64_t>() == 0) {
		return "\"size\" must be the zip's size in bytes";
	}
	mod.size = size->get<uint64_t>();
	if (mod.size > kPackageMaxBytes) return "the zip is larger than 256 MB";
	if (!parse_hex(string_of("sha256"), mod.sha256)) return "\"sha256\" must be 64 hex digits";
	return "";
}

} // namespace

bool is_https_url(std::string_view url)
{
	constexpr std::string_view kPrefix = "https://";
	if (url.size() <= kPrefix.size() || url.size() > 2048 || url.substr(0, kPrefix.size()) != kPrefix) return false;
	for (const char c : url) {
		const auto u = static_cast<unsigned char>(c);
		if (u <= 0x20 || u >= 0x7F || c == '"' || c == '\'' || c == '<' || c == '>' || c == '\\' || c == '`') return false;
	}
	const std::string_view host = url.substr(kPrefix.size(), url.find_first_of("/?#", kPrefix.size()) - kPrefix.size());
	return !host.empty() && host.find('@') == std::string_view::npos;
}

int compare_semver(std::string_view a, std::string_view b)
{
	a = a.substr(0, a.find('+'));
	b = b.substr(0, b.find('+'));
	const size_t dashA = a.find('-');
	const size_t dashB = b.find('-');
	std::string_view coreA = a.substr(0, dashA);
	std::string_view coreB = b.substr(0, dashB);
	for (int i = 0; i < 3; i++) {
		if (const int c = compare_numbers(next_part(coreA, '.'), next_part(coreB, '.')); c != 0) return c;
	}
	// A version with a prerelease part comes before the one without.
	if (dashA == std::string_view::npos || dashB == std::string_view::npos) {
		return dashA == dashB ? 0 : dashA == std::string_view::npos ? 1 : -1;
	}
	std::string_view preA = a.substr(dashA + 1);
	std::string_view preB = b.substr(dashB + 1);
	while (!preA.empty() && !preB.empty()) {
		const std::string_view x = next_part(preA, '.');
		const std::string_view y = next_part(preB, '.');
		const bool numX = digits_only(x), numY = digits_only(y);
		if (numX && numY) {
			if (const int c = compare_numbers(x, y); c != 0) return c;
		} else if (numX != numY) {
			return numX ? -1 : 1;
		} else if (x != y) {
			return x < y ? -1 : 1;
		}
	}
	return preA.empty() && preB.empty() ? 0 : preA.empty() ? -1 : 1;
}

ModIndex parse_index(std::string_view text, std::string_view buildVersion, bool local)
{
	ModIndex index;
	const auto fail = [&](const char* message) {
		index.mods.clear();
		index.error = message;
		return index;
	};
	if (text.size() > kIndexMaxBytes) return fail("The mod list is too large.");
	if (json_depth(text) > 8) return fail("The mod list isn't valid.");
	try {
		const json root = json::parse(text, nullptr, false);
		if (root.is_discarded() || !root.is_object()) return fail("The mod list isn't valid.");
		const auto format = root.find("format");
		if (format == root.end() || !format->is_number_integer()) return fail("The mod list isn't valid.");
		if (format->get<int64_t>() != 1) return fail("The mod list needs a newer Moonsprout.");
		const auto mods = root.find("mods");
		if (mods == root.end() || !mods->is_array()) return fail("The mod list isn't valid.");
		if (mods->size() > kIndexMaxMods) return fail("The mod list is too large.");
		std::set<std::string> ids;
		for (size_t i = 0; i < mods->size(); i++) {
			IndexMod mod;
			std::string problem = read_entry((*mods)[i], buildVersion, local, mod);
			if (problem.empty() && !ids.insert(mod.id).second) problem = "the id is listed twice";
			if (problem.empty()) {
				index.mods.push_back(std::move(mod));
			} else {
				index.skipped.push_back((mod.id.empty() ? "entry " + std::to_string(i + 1) : mod.id) + ": " + problem + ".");
			}
		}
	} catch (...) {
		return fail("The mod list couldn't be read.");
	}
	std::sort(index.mods.begin(), index.mods.end(), [](const IndexMod& a, const IndexMod& b) {
		return std::make_pair(ascii_lower(a.name), a.id) < std::make_pair(ascii_lower(b.name), b.id);
	});
	index.ok = true;
	return index;
}

std::vector<ModUpdate> find_updates(const std::vector<ModInfo>& installed, const ModIndex& index)
{
	std::vector<ModUpdate> updates;
	for (const ModInfo& mod : installed) {
		if (!mod.present || !valid_semver(mod.version)) continue;
		for (const IndexMod& listed : index.mods) {
			if (listed.id == mod.id && listed.compatible && compare_semver(listed.version, mod.version) > 0) {
				updates.push_back({mod.id, listed.name, mod.version, listed.version});
			}
		}
	}
	return updates;
}

} // namespace mppm::mods::pure
