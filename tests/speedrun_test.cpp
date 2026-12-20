// Speedrun timer rules (port/launcher/speedrun_core.hpp): drives Timer with made-up story samples.
// `cmake --build build-pc --target speedrun_test`, then run it (or `ctest -L unit`). Exit 0 on pass.
#include "launcher/speedrun_core.hpp"

#include <cstdio>
#include <string>

using namespace mppm::speedrun;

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

int main() {
    test_start_and_day_splits();
    test_loaded_save_does_not_start();
    test_reset_on_title();
    test_cave_splits();
    test_finish_and_best();
    test_cheats_never_best();
    test_format();
    if (sFailures != 0) {
        std::fprintf(stderr, "speedrun_test: %d failure(s)\n", sFailures);
        return 1;
    }
    std::printf("speedrun_test: ok\n");
    return 0;
}
