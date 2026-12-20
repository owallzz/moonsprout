#include "caveinfo.hpp"

#include <cstdlib>

namespace mppm::rando {

namespace {

bool is_separator(char c)
{
	return c == '\r' || c == '\n' || c == ' ' || c == '\t' || c == '{' || c == '}' || c == '#';
}

constexpr int kMaxCount = 4096; // far above any real file; guards against garbage

class Reader {
public:
	Reader(const TextDoc& doc, std::string* error) : mDoc(doc), mError(error) { }

	bool ok() const { return mOk; }
	size_t pos() const { return mPos; }

	// The next token's index; fails (once) at the end of the file.
	size_t take()
	{
		if (mPos >= mDoc.size()) {
			fail("the file ends early");
			return mDoc.size();
		}
		return mPos++;
	}
	std::string text() { return mDoc.token(take()); }
	int integer() { return to_int(text()); }
	int count()
	{
		const int n = integer();
		if (n < 0 || n > kMaxCount) {
			fail("a count is out of range");
			return 0;
		}
		return n;
	}

	std::vector<Param> params()
	{
		std::vector<Param> out;
		for (int guard = 0; guard < kMaxCount && mOk; guard++) {
			const std::string id = text();
			if (!mOk) break;
			if (id == "_eof") return out;
			take(); // size: 4, or -1 for a string; every value in these files is one token
			out.push_back({id, take()});
		}
		fail("a parameter block has no _eof");
		return out;
	}

	TekiEntry teki()
	{
		TekiEntry t;
		t.name   = text();
		t.weight = integer();
		t.type   = integer();
		return t;
	}

	void fail(const char* why)
	{
		if (mOk && mError != nullptr) *mError = why;
		mOk = false;
	}

private:
	const TextDoc& mDoc;
	std::string* mError;
	size_t mPos = 0;
	bool mOk    = true;
};

} // namespace

std::vector<Token> tokenize(const std::string& text)
{
	std::vector<Token> out;
	size_t i = 0;
	const size_t n = text.size();
	while (i < n) {
		const char c = text[i];
		if (c == '#') {
			while (i < n && text[i] != '\r' && text[i] != '\n') i++;
			continue;
		}
		if (is_separator(c) || c == '\0') {
			i++;
			continue;
		}
		const size_t start = i;
		while (i < n && !is_separator(text[i]) && text[i] != '\0') i++;
		out.push_back({start, i});
	}
	return out;
}

TextDoc::TextDoc(std::string text) : mText(std::move(text)), mTokens(tokenize(mText)) { }

std::string TextDoc::token(size_t i) const
{
	if (i >= mTokens.size()) return {};
	if (auto it = mEdits.find(i); it != mEdits.end()) return it->second;
	return mText.substr(mTokens[i].begin, mTokens[i].end - mTokens[i].begin);
}

void TextDoc::set(size_t i, std::string value)
{
	if (i >= mTokens.size()) return;
	if (value == mText.substr(mTokens[i].begin, mTokens[i].end - mTokens[i].begin)) {
		mEdits.erase(i);
	} else {
		mEdits[i] = std::move(value);
	}
}

std::string TextDoc::write() const
{
	if (mEdits.empty()) return mText;
	std::string out;
	out.reserve(mText.size() + 64);
	size_t at = 0;
	for (const auto& [i, value] : mEdits) {
		out.append(mText, at, mTokens[i].begin - at);
		out += value;
		at = mTokens[i].end;
	}
	out.append(mText, at, std::string::npos);
	return out;
}

int to_int(const std::string& s)
{
	// Like strtol (sign, then digits up to the first other character), but the same everywhere:
	// clamped to int, whatever the width of long, and no locale.
	size_t i = 0;
	while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
	bool neg = false;
	if (i < s.size() && (s[i] == '-' || s[i] == '+')) neg = s[i++] == '-';
	long long v = 0;
	for (; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++) {
		v = v * 10 + (s[i] - '0');
		if (v > 2147483648LL) v = 2147483648LL; // stays above every int
	}
	if (neg) v = -v;
	if (v > 2147483647LL) v = 2147483647LL;
	if (v < -2147483647LL - 1) v = -2147483647LL - 1;
	return static_cast<int>(v);
}

std::string CaveInfo::get(size_t floor, const std::string& id) const
{
	if (floor >= floors.size()) return {};
	for (const Param& p : floors[floor].params) {
		if (p.id == id) return doc.token(p.tok);
	}
	return {};
}

int CaveInfo::get_int(size_t floor, const std::string& id, int fallback) const
{
	const std::string v = get(floor, id);
	return v.empty() ? fallback : to_int(v);
}

bool CaveInfo::set(size_t floor, const std::string& id, const std::string& value)
{
	if (floor >= floors.size()) return false;
	for (const Param& p : floors[floor].params) {
		if (p.id == id) {
			doc.set(p.tok, value);
			return true;
		}
	}
	return false;
}

int CaveInfo::item_weight(size_t floor, size_t i) const
{
	return to_int(doc.token(floors[floor].items[i].weightTok));
}

void CaveInfo::set_item(size_t floor, size_t i, const std::string& name, int weight)
{
	doc.set(floors[floor].items[i].nameTok, name);
	doc.set(floors[floor].items[i].weightTok, std::to_string(weight));
}

std::optional<CaveInfo> parse_caveinfo(std::string text, std::string* error)
{
	CaveInfo cave;
	cave.doc = TextDoc(std::move(text));
	Reader r(cave.doc, error);
	cave.params = r.params();
	const int floorCount = r.count();
	for (int f = 0; f < floorCount && r.ok(); f++) {
		Floor floor;
		floor.params = r.params();
		int n = r.count();
		for (int i = 0; i < n && r.ok(); i++) floor.teki.push_back(r.teki());
		n = r.count();
		for (int i = 0; i < n && r.ok(); i++) {
			ItemEntry e;
			e.nameTok   = r.take();
			e.weightTok = r.take();
			floor.items.push_back(e);
		}
		n = r.count();
		for (int i = 0; i < n && r.ok(); i++) {
			GateEntry g;
			g.name   = r.text();
			g.life   = r.text();
			g.weight = r.integer();
			floor.gates.push_back(g);
		}
		int version = 0;
		for (const Param& p : floor.params) {
			if (p.id == "f015") version = to_int(cave.doc.token(p.tok));
		}
		if (version >= 1) {
			n = r.count();
			for (int i = 0; i < n && r.ok(); i++) {
				CapEntry c;
				c.empty = r.integer() != 0;
				if (!c.empty) c.teki = r.teki();
				floor.caps.push_back(c);
			}
		}
		cave.floors.push_back(std::move(floor));
	}
	if (!r.ok()) return std::nullopt;
	return cave;
}

} // namespace mppm::rando
