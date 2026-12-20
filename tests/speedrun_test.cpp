// Speedrun kit (docs/launcher/SPEEDRUN.md): the timer rules (speedrun_core.hpp) driven with made-up
// story samples, set-seed parsing and derivation (seed.hpp) and the LiveSplit feed (livesplit_core.hpp).
// `cmake --build build-pc --target speedrun_test`, then run it (or `ctest -L unit`). Exit 0 on pass.
#include "launcher/livesplit_core.hpp"
#include "launcher/seed.hpp"
#include "launcher/speedrun_core.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace mppm::speedrun;
namespace seed = mppm::seed;

static int sFailures = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond);          \
            ++sFailures;                                                                           \
        }                                                                                          \
    } while (0)

static Sample at(int state, int day = 0, int floor = -1, bool debtPaid = false) {
    Sample s;
    s.story = true;
    s.state = state;
    s.day = day;
    s.floor = floor;
    s.debtPaid = debtPaid;
    return s;
}

static Sample title() {
    return Sample{};
}

// File select at t=0, a new file picked at t=1000, day 1 from t=5000.
static void begin_new_file(Timer& t) {
    t.update(at(kFile, -1), 0, false);
    t.update(at(kMovie, 0), 1000, false);
    t.update(at(kGame, 0), 5000, false);
}

static void test_start_and_day_splits() {
    Timer t;
    t.update(title(), 0, false);
    CHECK(t.phase() == Phase::Idle);
    begin_new_file(t);
    CHECK(t.phase() == Phase::Running);
    CHECK(t.elapsed(5000) == 4000); // dated from leaving file select
    t.update(at(kDayEnd, 0), 60000, false);
    CHECK(t.splits().size() == 1 && t.splits()[0].name == "Day 1" && t.splits()[0].time == 59000);
    t.update(at(kDayEnd, 1), 61000, false); // still day end (the count advanced inside it)
    CHECK(t.splits().size() == 1);
    t.update(at(kSelect, 1), 62000, false);
    t.update(at(kGame, 1), 64000, false);
    t.update(at(kGame, 1), 120000, false);
    t.update(at(kDayEnd, 1), 121000, false);
    CHECK(t.splits().size() == 2 && t.splits()[1].name == "Day 2");
}

static void test_loaded_save_does_not_start() {
    Timer t;
    t.update(at(kFile, -1), 0, false);
    t.update(at(kLoad, 4), 1000, false);
    CHECK(t.phase() == Phase::Pending);
    t.update(at(kGame, 4), 2000, false);
    CHECK(t.phase() == Phase::Idle);
    t.update(at(kDayEnd, 4), 3000, false);
    CHECK(t.splits().empty());
}

static void test_reset_on_title() {
    Timer t;
    begin_new_file(t);
    t.update(at(kDayEnd, 0), 6000, false);
    t.update(title(), 7000, false);
    CHECK(t.phase() == Phase::Idle && t.splits().empty() && t.elapsed(8000) == 0);
}

static void test_cave_splits() {
    Timer t;
    t.set_cave_splits(true);
    begin_new_file(t);
    t.update(at(kCave, 0, 0), 10000, false);
    t.update(at(kLoad, 0), 11000, false); // down a hole
    t.update(at(kCave, 0, 1), 12000, false);
    CHECK(t.splits().size() == 1 && t.splits()[0].name == "Day 1 - Sublevel 1");
    t.update(at(kCaveResult, 0), 13000, false); // geyser
    CHECK(t.splits().size() == 2 && t.splits()[1].name == "Day 1 - Sublevel 2");
    t.update(at(kGame, 0), 14000, false);
    t.update(at(kCave, 0, 0), 15000, false); // a second cave the same day
    t.update(at(kCave, 0, 1), 16000, false);
    CHECK(t.splits().size() == 3 && t.splits()[2].name == "Day 1 - Sublevel 1 (2)");

    Timer off;
    begin_new_file(off);
    off.update(at(kCave, 0, 0), 10000, false);
    off.update(at(kCave, 0, 1), 12000, false);
    off.update(at(kCaveResult, 0), 13000, false);
    CHECK(off.splits().empty());
}

static void test_finish_and_best() {
    Timer t;
    begin_new_file(t);
    t.update(at(kDayEnd, 0), 51000, false);
    t.update(at(kGame, 1), 52000, false);
    t.update(at(kEnding, 2), 101000, false);
    CHECK(t.phase() == Phase::Finished);
    CHECK(t.elapsed(999999) == 100000);
    CHECK(t.splits().back().name == "Debt repaid");
    auto first = t.take_finish();
    CHECK(first && *first);
    CHECK(!t.take_finish());
    CHECK(t.best().total == 100000 && t.best().splits.at("Day 1") == 50000);
    t.update(at(kEnding, 2), 102000, false);
    CHECK(t.elapsed(999999) == 100000); // frozen

    // A slower second run compares with the best and does not replace it.
    t.update(title(), 200000, false);
    CHECK(t.phase() == Phase::Finished); // still shown at the title
    t.update(at(kFile, -1), 200000, false);
    t.update(at(kMovie, 0), 201000, false);
    CHECK(t.splits().empty());
    t.update(at(kGame, 0), 202000, false);
    t.update(at(kDayEnd, 0), 241000, false);
    CHECK(t.splits()[0].bestTime && *t.splits()[0].bestTime == 50000 && t.splits()[0].time == 40000);
    t.update(at(kEnding, 1), 321000, false);
    auto second = t.take_finish();
    CHECK(second && !*second);
    CHECK(t.best().total == 100000);
}

static void test_cheats_never_best() {
    Timer t;
    begin_new_file(t);
    t.update(at(kGame, 0), 6000, true);
    t.update(at(kGame, 0), 7000, false);
    t.update(at(kEnding, 0), 8000, false);
    CHECK(t.cheated());
    auto result = t.take_finish();
    CHECK(result && !*result);
    CHECK(t.best().empty());
}

static void test_format() {
    CHECK(format_time(0) == "0:00.0");
    CHECK(format_time(61234) == "1:01.2");
    CHECK(format_time(3600000 + 125000) == "1:02:05.0");
    CHECK(format_delta(4200) == "+0:04.2");
    CHECK(format_delta(-4200) == "\xe2\x88\x92" "0:04.2");
}


// ---- Set seed (port/launcher/seed.hpp) ----

static void test_seed_parse() {
    CHECK(!seed::parse(""));
    CHECK(!seed::parse("   \t"));
    CHECK(seed::parse("0x1A2B3C4D") == 0x1A2B3C4Du);
    CHECK(seed::parse("0X1a2b3c4d") == 0x1A2B3C4Du);
    CHECK(seed::parse("  0x1A2B3C4D  ") == 0x1A2B3C4Du);
    CHECK(seed::parse("0xff") == 0xFFu);
    CHECK(seed::parse("1A2B3C4D") == 0x1A2B3C4Du); // eight hex digits without 0x
    CHECK(seed::parse("12345") == 12345u);          // digits only: decimal
    CHECK(seed::parse("12345678") == 12345678u);    // even eight of them
    CHECK(seed::parse("4294967295") == 0xFFFFFFFFu);
    CHECK(seed::parse("4294967296") == seed::hash("4294967296")); // too big: a word
    CHECK(seed::parse("moon") == seed::hash("moon"));
    CHECK(seed::parse(" moon ") == seed::hash("moon"));
    CHECK(seed::parse("0xZZ") == seed::hash("0xZZ"));
    // What format() writes, parse() reads back.
    for (const seed::Seed s : {0u, 1u, 0xDEADBEEFu, 0xFFFFFFFFu}) {
        CHECK(seed::parse(seed::format(s)) == s);
    }
    CHECK(seed::format(0x1A2B3C4Du) == "0x1A2B3C4D");
}

static void test_seed_derive_stable() {
    // Pinned values: a change here changes every set-seed layout players have shared.
    CHECK(seed::hash("") == 2166136261u);
    CHECK(seed::hash("a") == 0xE40C292Cu); // FNV-1a 32 reference value
    CHECK(seed::mix(0) == 0);
    CHECK(seed::derive(0x1A2B3C4Du, "cave:tutorial_1.txt", 0) == 0x96567F25u);
    CHECK(seed::derive(0x1A2B3C4Du, "cave:tutorial_1.txt", 1) == 0xF1E45EC2u);
    CHECK(seed::derive(seed::hash("moon"), "cave:last_3.txt", 13) == 0x1DA7BAE2u);
    // Different labels, indexes and seeds give different streams.
    CHECK(seed::derive(1, "cave:a", 0) != seed::derive(1, "cave:b", 0));
    CHECK(seed::derive(1, "cave:a", 0) != seed::derive(1, "cave:a", 1));
    CHECK(seed::derive(1, "cave:a", 0) != seed::derive(2, "cave:a", 0));
}

// ---- LiveSplit feed (port/launcher/livesplit_core.hpp) ----

static std::string joined(const std::vector<std::string>& commands) {
    std::string out;
    for (const auto& c : commands) {
        out += out.empty() ? "" : "|";
        out += c;
    }
    return out;
}

static const char* const kStart = "reset|starttimer|initgametime|pausegametime";

static void test_livesplit_run() {
    Timer t;
    LiveSplitFeed f;
    t.update(at(kFile, -1), 0, false);
    CHECK(joined(f.update(t, 0)).empty());
    t.update(at(kMovie, 0), 1000, false);
    CHECK(joined(f.update(t, 1000)).empty()); // pending: nothing yet
    t.update(at(kGame, 0), 5000, false);
    CHECK(joined(f.update(t, 5000)) == std::string(kStart) + "|setgametime 0:00:04.000");
    t.update(at(kGame, 0), 5100, false);
    CHECK(joined(f.update(t, 5100)).empty()); // game time every 250 ms
    t.update(at(kGame, 0), 5300, false);
    CHECK(joined(f.update(t, 5300)) == "setgametime 0:00:04.300");
    t.update(at(kDayEnd, 0), 60000, false);
    CHECK(joined(f.update(t, 60000)) == "setgametime 0:00:59.000|split");
    t.update(at(kGame, 1), 61000, false);
    CHECK(joined(f.update(t, 61000)) == "setgametime 0:01:00.000");
    t.update(at(kEnding, 1), 101000, false);
    CHECK(joined(f.update(t, 101000)) == "setgametime 0:01:40.000|split"); // the finish
    t.update(at(kEnding, 1), 102000, false);
    CHECK(joined(f.update(t, 102000)).empty()); // finished: LiveSplit keeps the time
    t.update(title(), 103000, false);
    CHECK(joined(f.update(t, 103000)).empty());

    // The next run, straight from the finished one.
    t.update(at(kFile, -1), 200000, false);
    t.update(at(kMovie, 0), 201000, false);
    CHECK(joined(f.update(t, 201000)).empty());
    t.update(at(kGame, 0), 202000, false);
    CHECK(joined(f.update(t, 202000)) == std::string(kStart) + "|setgametime 0:00:01.000");

    // Abandoned before the finish.
    t.update(title(), 210000, false);
    CHECK(joined(f.update(t, 210000)) == "reset");
    t.update(title(), 211000, false);
    CHECK(joined(f.update(t, 211000)).empty());
}

static void test_livesplit_resync() {
    Timer t;
    LiveSplitFeed f;
    begin_new_file(t);
    f.update(t, 5000);
    t.update(at(kDayEnd, 0), 60000, false);
    f.update(t, 60000);
    t.update(at(kGame, 1), 70000, false);
    f.update(t, 70000);
    // Reconnected: the run so far is sent again.
    f.resync();
    t.update(at(kGame, 1), 70100, false);
    CHECK(joined(f.update(t, 70100)) ==
          std::string(kStart) + "|setgametime 0:00:59.000|split|setgametime 0:01:09.100");
    // A finished run is not sent again after a reconnect.
    t.update(at(kEnding, 1), 80000, false);
    CHECK(joined(f.update(t, 80000)) == "setgametime 0:01:19.000|split");
    f.resync();
    CHECK(joined(f.update(t, 81000)).empty());
    // Nor is one finished before the feed (LiveSplit turned on afterwards) saw it run.
    LiveSplitFeed late;
    CHECK(joined(late.update(t, 82000)).empty());
    late.resync();
    CHECK(joined(late.update(t, 83000)).empty());
    // A resync with no run in progress sends nothing, and nothing later either.
    LiveSplitFeed idle;
    Timer none;
    idle.resync();
    CHECK(joined(idle.update(none, 0)).empty());
    begin_new_file(none);
    CHECK(joined(idle.update(none, 5000)) == std::string(kStart) + "|setgametime 0:00:04.000");
}

static void test_livesplit_time() {
    CHECK(livesplit_time(0) == "0:00:00.000");
    CHECK(livesplit_time(-5) == "0:00:00.000");
    CHECK(livesplit_time(3723456) == "1:02:03.456");
    CHECK(livesplit_time(36000000) == "10:00:00.000");
}

static void test_livesplit_address() {
    std::string host;
    uint16_t port = 0;
    CHECK(parse_livesplit_address("", host, port) && host == "localhost" && port == kLiveSplitPort);
    CHECK(parse_livesplit_address("localhost:16834", host, port) && host == "localhost" && port == 16834);
    CHECK(parse_livesplit_address("  192.168.1.20:9000 ", host, port) && host == "192.168.1.20" && port == 9000);
    CHECK(parse_livesplit_address("streampc", host, port) && host == "streampc" && port == kLiveSplitPort);
    CHECK(parse_livesplit_address("[::1]:16835", host, port) && host == "::1" && port == 16835);
    CHECK(parse_livesplit_address("[::1]", host, port) && host == "::1" && port == kLiveSplitPort);
    CHECK(parse_livesplit_address("fe80::1", host, port) && host == "fe80::1" && port == kLiveSplitPort);
    CHECK(!parse_livesplit_address(":16834", host, port));
    CHECK(!parse_livesplit_address("host:", host, port));
    CHECK(!parse_livesplit_address("host:0", host, port));
    CHECK(!parse_livesplit_address("host:65536", host, port));
    CHECK(!parse_livesplit_address("host:12ab", host, port));
    CHECK(!parse_livesplit_address("[::1", host, port));
    CHECK(!parse_livesplit_address("[::1]x", host, port));
    CHECK(!parse_livesplit_address("[]:16834", host, port));
}

int main() {
    test_start_and_day_splits();
    test_loaded_save_does_not_start();
    test_reset_on_title();
    test_cave_splits();
    test_finish_and_best();
    test_cheats_never_best();
    test_format();
    test_seed_parse();
    test_seed_derive_stable();
    test_livesplit_run();
    test_livesplit_resync();
    test_livesplit_time();
    test_livesplit_address();
    if (sFailures != 0) {
        std::fprintf(stderr, "speedrun_test: %d failure(s)\n", sFailures);
        return 1;
    }
    std::printf("speedrun_test: ok\n");
    return 0;
}
