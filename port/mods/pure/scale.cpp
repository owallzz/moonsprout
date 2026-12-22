// Data-mod overlay, the "scale" key: see scale.hpp.
#include "scale.hpp"

namespace mppm::mods::pure {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// The next token at or after `pos` ('#' starts a comment to the end of the line); empty at the end.
// Comments are Shift-JIS on the disc: no second byte of a character is a line end.
std::string_view next_token(std::string_view s, size_t* pos)
{
	size_t i = *pos;
	while (i < s.size()) {
		if (space(s[i])) {
			i++;
		} else if (s[i] == '#') {
			while (i < s.size() && s[i] != '\n' && s[i] != '\r') i++;
		} else {
			break;
		}
	}
	const size_t start = i;
	while (i < s.size() && !space(s[i]) && s[i] != '#') i++;
	*pos = i;
	return s.substr(start, i - start);
}

// "[-]digits[.digits]" (at most 7 before and 6 after the point) times milli / 1000, rounded half away
// from zero, written with 6 decimals, or none when the input has no point.
bool scale_number(std::string_view t, uint32_t milli, std::string* out)
{
	const bool negative = !t.empty() && t[0] == '-';
	if (negative) t.remove_prefix(1);
	uint64_t whole = 0, micro = 0;
	size_t digits = 0, decimals = 0;
	bool point = false;
	for (const char c : t) {
		if (c == '.' && !point) {
			point = true;
		} else if (c < '0' || c > '9') {
			return false;
		} else if (!point) {
			if (++digits > 7) return false;
			whole = whole * 10 + (uint64_t)(c - '0');
		} else if (++decimals > 6) {
			if (c != '0') return false;
		} else {
			micro = micro * 10 + (uint64_t)(c - '0');
		}
	}
	if (digits == 0) return false;
	for (size_t d = decimals; d < 6; d++) micro *= 10;
	const uint64_t product = (whole * 1000000 + micro) * milli; // < 1e13 * 1e5
	std::string text;
	if (point) {
		const uint64_t r = (product + 500) / 1000;
		std::string frac = std::to_string(r % 1000000);
		text = std::to_string(r / 1000000) + "." + std::string(6 - frac.size(), '0') + frac;
	} else {
		text = std::to_string((product + 500000000) / 1000000000);
	}
	*out = (negative ? "-" : "") + text;
	return true;
}

} // namespace

std::string scale_rule_text(const std::vector<ScaleValue>& values)
{
	std::string s = "mppm-scale-v1\n";
	for (const ScaleValue& v : values) {
		s += std::to_string(v.group) + " " + v.id + " " + std::to_string(v.milli) + "\n";
	}
	return s;
}

bool apply_scale(std::string_view text, const std::vector<ScaleValue>& values, std::string* out, std::string* error)
{
	out->clear();
	std::vector<bool> done(values.size(), false);
	size_t pos = 0, copied = 0;
	int group = 0;
	while (true) {
		const std::string_view open = next_token(text, &pos);
		if (open.empty()) break;
		if (open != "{") {
			*error = "The file is not a parameter file, so its values cannot be scaled.";
			return false;
		}
		group++;
		while (true) {
			const std::string_view tag = next_token(text, &pos);
			if (tag == "}") break;
			if (tag == "{_eof}") continue;
			const std::string_view size  = next_token(text, &pos);
			const std::string_view value = next_token(text, &pos);
			if (tag.size() != 6 || tag.front() != '{' || tag.back() != '}' || size.empty() || value.empty()) {
				*error = "The file is not a parameter file, so its values cannot be scaled.";
				return false;
			}
			for (size_t i = 0; i < values.size(); i++) {
				if (done[i] || values[i].group != group || tag.substr(1, 4) != values[i].id) continue;
				std::string number;
				if (!scale_number(value, values[i].milli, &number)) {
					*error = "The value " + values[i].id + " is not a number that can be scaled.";
					return false;
				}
				const size_t start = (size_t)(value.data() - text.data());
				out->append(text.substr(copied, start - copied));
				out->append(number);
				copied  = pos;
				done[i] = true;
			}
		}
	}
	for (size_t i = 0; i < values.size(); i++) {
		if (done[i]) continue;
		*error = "The file has no value " + values[i].id + " in group " + std::to_string(values[i].group) + ".";
		return false;
	}
	out->append(text.substr(copied));
	return true;
}

} // namespace mppm::mods::pure
