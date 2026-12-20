#include "permalink.hpp"

namespace mppm::rando {

namespace {

constexpr char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr size_t kBytes    = 12;
constexpr size_t kDigits   = 20; // 100 bits; the top 4 are zero
constexpr const char* kPrefix = "MSR1-";

// ASCII only, so a permalink reads the same whatever the C locale.
char ascii_upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }
bool ascii_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; }

int digit_value(char c)
{
	c = ascii_upper(c);
	if (c == 'O') c = '0';
	if (c == 'I' || c == 'L') c = '1';
	for (int i = 0; i < 32; i++) {
		if (kAlphabet[i] == c) return i;
	}
	return -1;
}

void set_error(std::string* error, const char* why)
{
	if (error != nullptr) *error = why;
}

} // namespace

uint16_t crc16(const uint8_t* data, size_t n)
{
	uint16_t crc = 0xFFFF;
	for (size_t i = 0; i < n; i++) {
		crc ^= static_cast<uint16_t>(data[i]) << 8;
		for (int b = 0; b < 8; b++) {
			crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021) : static_cast<uint16_t>(crc << 1);
		}
	}
	return crc;
}

std::string encode_permalink(const Config& config)
{
	uint8_t b[kBytes] = {};
	b[0] = kPermalinkVersion;
	b[1] = static_cast<uint8_t>((config.options.treasures ? 1 : 0) | (config.options.layouts ? 2 : 0) |
	                            (config.options.onions ? 4 : 0));
	for (int i = 0; i < 8; i++) b[2 + i] = static_cast<uint8_t>(config.seed >> (8 * i));
	const uint16_t crc = crc16(b, 10);
	b[10] = static_cast<uint8_t>(crc >> 8);
	b[11] = static_cast<uint8_t>(crc);

	// 96 bits, most significant first, as 20 five-bit digits (4 zero bits on top).
	std::string digits;
	for (size_t d = 0; d < kDigits; d++) {
		const int bitPos = static_cast<int>(kDigits - 1 - d) * 5; // bit index of the digit's lowest bit
		int v = 0;
		for (int k = 4; k >= 0; k--) {
			const int bit = bitPos + k; // 0 = least significant bit of b[11]
			int value     = 0;
			if (bit < 96) {
				const int byte = 11 - bit / 8;
				value          = (b[byte] >> (bit % 8)) & 1;
			}
			v = (v << 1) | value;
		}
		digits += kAlphabet[v];
	}
	std::string out = kPrefix;
	for (size_t i = 0; i < digits.size(); i++) {
		if (i > 0 && i % 5 == 0) out += '-';
		out += digits[i];
	}
	return out;
}

std::optional<Config> decode_permalink(const std::string& text, std::string* error)
{
	size_t start = 0;
	while (start < text.size() && ascii_space(text[start])) start++;
	size_t end = text.size();
	while (end > start && ascii_space(text[end - 1])) end--;
	const std::string t = text.substr(start, end - start);
	if (t.size() < 4) {
		set_error(error, "not a permalink (it starts with MSR1-)");
		return std::nullopt;
	}
	std::string head;
	for (int i = 0; i < 4; i++) head += static_cast<char>(ascii_upper(t[i]));
	if (head != "MSR1") {
		set_error(error, head.rfind("MSR", 0) == 0 ? "made by a newer version (unknown format)"
		                                            : "not a permalink (it starts with MSR1-)");
		return std::nullopt;
	}
	std::string digits;
	for (size_t i = 4; i < t.size(); i++) {
		const char c = t[i];
		if (c == '-' || c == ' ') continue;
		if (digit_value(c) < 0) {
			set_error(error, "has a character that is not a permalink digit");
			return std::nullopt;
		}
		digits += c;
	}
	if (digits.size() != kDigits) {
		set_error(error, "has the wrong length");
		return std::nullopt;
	}
	uint8_t b[kBytes] = {};
	for (size_t d = 0; d < kDigits; d++) {
		const int v      = digit_value(digits[d]);
		const int bitPos = static_cast<int>(kDigits - 1 - d) * 5;
		for (int k = 0; k < 5; k++) {
			if (!((v >> k) & 1)) continue;
			const int bit = bitPos + k;
			if (bit >= 96) {
				set_error(error, "is not a valid permalink (checksum)");
				return std::nullopt;
			}
			b[11 - bit / 8] |= static_cast<uint8_t>(1u << (bit % 8));
		}
	}
	const uint16_t crc = crc16(b, 10);
	if (b[10] != static_cast<uint8_t>(crc >> 8) || b[11] != static_cast<uint8_t>(crc)) {
		set_error(error, "is not a valid permalink (checksum)");
		return std::nullopt;
	}
	if (b[0] != kPermalinkVersion) {
		set_error(error, "made by a newer version (unknown format)");
		return std::nullopt;
	}
	if ((b[1] & ~7u) != 0) {
		set_error(error, "asks for options this version does not have");
		return std::nullopt;
	}
	if (b[1] == 0) {
		set_error(error, "turns every option off");
		return std::nullopt;
	}
	Config c;
	c.options.treasures = (b[1] & 1) != 0;
	c.options.layouts   = (b[1] & 2) != 0;
	c.options.onions    = (b[1] & 4) != 0;
	for (int i = 0; i < 8; i++) c.seed |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
	return c;
}

std::optional<uint64_t> seed_from_text(const std::string& text)
{
	size_t start = 0;
	while (start < text.size() && ascii_space(text[start])) start++;
	size_t end = text.size();
	while (end > start && ascii_space(text[end - 1])) end--;
	if (start == end) return std::nullopt;
	const std::string t = text.substr(start, end - start);
	bool allDigits = t.size() <= 20;
	for (char c : t) allDigits = allDigits && c >= '0' && c <= '9';
	if (allDigits) {
		uint64_t v = 0;
		bool fits  = true;
		for (char c : t) {
			const uint64_t d = static_cast<uint64_t>(c - '0');
			if (v > (UINT64_MAX - d) / 10) {
				fits = false;
				break;
			}
			v = v * 10 + d;
		}
		if (fits) return v;
	}
	uint64_t h = 0xcbf29ce484222325ull;
	for (char c : t) {
		h ^= static_cast<uint8_t>(c);
		h *= 0x100000001b3ull;
	}
	return h;
}

} // namespace mppm::rando
