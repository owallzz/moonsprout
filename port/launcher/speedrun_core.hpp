#pragma once
// The speedrun timer's rules (interface.speedrunTimer, docs/launcher/SPEEDRUN.md), apart from the
// game and the UI so tests/speedrun_test.cpp can drive them with made-up samples.
//
// Timer::update is fed one Sample of the story state per frame and a run clock that stops while the
// port holds the game (Pause While Menu Is Open, Pause in Background): those pauses do not exist on
// a console, so they never count. Loads, cutscenes and the game's own pause menu do count.
//
//   start   a new file leaves file select (the run is dated from that frame) and day 1 begins;
//           a save loaded on a later day starts nothing
//   split   every day end ("Day N"); with cave splits on, also every sublevel left by a hole or a
//           geyser ("Day N - Sublevel K")
//   finish  the debt is repaid ("Debt repaid")
//   reset   back to file select or the title before the finish
//
// The personal best is the finished run with the lowest total, kept with its split times by name.
// A run that had a cheat on at any point is timed but never becomes the personal best.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mppm::speedrun {

using Ms = int64_t;

// Game::SingleGame::StateID (include/Game/SingleGame.h).
enum GameState : int {
    kNone = -1,
    kFile = 0,
    kSelect = 1,
    kLoad = 2,
    kGame = 3,
    kCave = 4,
    kDayEnd = 5,
    kCaveDayEnd = 6,
    kMainResult = 7,
    kCaveResult = 8,
    kMovie = 9,
    kZukan = 10,
    kEnding = 11,
};

struct Sample {
    bool story = false;   // a story-mode game section is on screen
    int state = kNone;    // its SingleGame state
    int day = -1;         // TimeMgr::mDayCount: 0 on day 1
    int floor = -1;       // 0-based cave sublevel while in a cave, else -1
    bool debtPaid = false;
};

struct Split {
    std::string name;
    Ms time = 0;                 // run time at the split
    std::optional<Ms> bestTime;  // the personal best's time at the split of the same name
};

struct Best {
    Ms total = 0;
    std::map<std::string, Ms> splits;
    bool empty() const { return total <= 0; }
};

enum class Phase { Idle, Pending, Running, Finished };

class Timer {
public:
    void set_cave_splits(bool on) { mCaveSplits = on; }
    void set_best(Best best) { mBest = std::move(best); }
    const Best& best() const { return mBest; }

    // now: the run clock in ms (monotonic, stopped while the port holds the game).
    // cheats: whether any cheat setting is on this frame.
    void update(const Sample& s, Ms now, bool cheats);

    Phase phase() const { return mPhase; }
    // The run time: live while running, frozen once finished, 0 otherwise.
    Ms elapsed(Ms now) const;
    const std::vector<Split>& splits() const { return mSplits; }
    bool cheated() const { return mCheated; }
    // Once per finished run: true when it became the new personal best (mBest was replaced).
    std::optional<bool> take_finish();
    // The splits recorded by the last update() call (for the overlay's flash), cleared each update.
    int new_splits() const { return mNewSplits; }

private:
    void start(Ms at);
    void reset();
    void split(std::string name, Ms now);
    void finish(Ms now);

    Best mBest;
    std::vector<Split> mSplits;
    Phase mPhase = Phase::Idle;
    Ms mStart = 0;
    Ms mEnd = 0;
    Ms mPendingAt = 0;
    int mPrevState = kNone;
    bool mPrevStory = false;
    bool mPrevDebtPaid = false;
    int mDay = 0;    // last day seen in the field or a cave
    int mFloor = -1; // last sublevel seen in a cave
    int mNewSplits = 0;
    bool mCaveSplits = false;
    bool mCheated = false;
    std::optional<bool> mFinishResult;
};

// "M:SS.t" under an hour, "H:MM:SS.t" from there.
std::string format_time(Ms ms);
// "+M:SS.t" / "-M:SS.t" (U+2212 for the minus sign).
std::string format_delta(Ms ms);

} // namespace mppm::speedrun
