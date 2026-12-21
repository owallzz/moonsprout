#pragma once
// Seeded randomizer (docs/RANDOMIZER.md): a reader and writer for the game's text files in the
// layout of Stream's text mode (src/sysCommonU/stream.cpp): tokens are separated by \r \n space \t
// { and }, and '#' starts a comment that runs to the end of the line (also right after a token).
//
// Files are kept as text: the parser records where each value token is, and edits replace those
// tokens only, so a written file is the original byte for byte except for the edited values
// (comments, spacing and the game's Shift-JIS notes stay as they were).

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mppm::rando {

struct Token {
	size_t begin = 0; // byte offset in the text
	size_t end   = 0; // one past the last byte
};

// Splits text the way Stream::getNextToken does.
std::vector<Token> tokenize(const std::string& text);

// A text file being edited: the original bytes, their tokens and the replaced tokens.
class TextDoc {
public:
	TextDoc() = default;
	explicit TextDoc(std::string text);

	const std::string& original() const { return mText; }
	size_t size() const { return mTokens.size(); }
	std::string token(size_t i) const; // current text (edited or original); "" past the end
	void set(size_t i, std::string value);
	std::string write() const;

private:
	std::string mText;
	std::vector<Token> mTokens;
	std::map<size_t, std::string> mEdits;
};

// Parameters (src/sysCommonU/parameters.cpp): repeated "id size value" until the id _eof.
struct Param {
	std::string id;
	size_t tok = 0; // token index of the value
};

struct TekiEntry {
	std::string name;
	int weight = 0;
	int type   = 0;
};

struct ItemEntry {
	size_t nameTok   = 0;
	size_t weightTok = 0;
};

struct GateEntry {
	std::string name;
	std::string life;
	int weight = 0;
};

struct CapEntry {
	bool empty = true; // the byte before the entry: 1 = no enemy
	TekiEntry teki;
};

struct Floor {
	std::vector<Param> params;
	std::vector<TekiEntry> teki;
	std::vector<ItemEntry> items;
	std::vector<GateEntry> gates;
	std::vector<CapEntry> caps;
};

// A caveinfo file (src/plugProjectKandoU/gameCaveInfo.cpp CaveInfo::read): Params, floor count,
// then per floor Params (f000..f017), teki (name weight type), items (name weight), gates
// (name life weight) and, from f015 >= 1, caps (byte, then a teki entry when the byte is 0).
struct CaveInfo {
	TextDoc doc;
	std::vector<Param> params;
	std::vector<Floor> floors;

	// Value text of a floor parameter ("" when the floor does not have it).
	std::string get(size_t floor, const std::string& id) const;
	int get_int(size_t floor, const std::string& id, int fallback = 0) const;
	// Replaces a floor parameter that the file has. False when it does not.
	bool set(size_t floor, const std::string& id, const std::string& value);

	std::string item_name(size_t floor, size_t i) const { return doc.token(floors[floor].items[i].nameTok); }
	int item_weight(size_t floor, size_t i) const;
	void set_item(size_t floor, size_t i, const std::string& name, int weight);

	std::string write() const { return doc.write(); }
};

// Parses a caveinfo file. Rejects counts out of range and files that end early.
std::optional<CaveInfo> parse_caveinfo(std::string text, std::string* error = nullptr);

// The game's atoi-like reading of an integer token (leading sign and digits; anything else 0).
int to_int(const std::string& s);

} // namespace mppm::rando
