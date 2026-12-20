#include "speedrun_core.hpp"

#include <cstdio>
#include <cstdlib>

namespace mppm::speedrun {

void Timer::update(const Sample& s, Ms now, bool cheats) {
    mNewSplits = 0;
    const int prev = mPrevStory ? mPrevState : kNone;
    const int cur = s.story ? s.state : kNone;
    mPrevStory = s.story;
    mPrevState = s.state;

    // Back at the title or file select before the finish: the run is abandoned. A finished run
    // stays on screen until the next one begins.
    if ((mPhase == Phase::Pending || mPhase == Phase::Running) && (cur == kNone || cur == kFile)) {
        reset();
    }

    // A file was picked: a run begins if it turns out to be a new game (day 1, debt unpaid).
    if (prev == kFile && cur != kFile && cur != kNone) {
        reset();
        mPhase = Phase::Pending;
        mPendingAt = now;
    }

    if (cheats && (mPhase == Phase::Pending || mPhase == Phase::Running)) {
        mCheated = true;
    }

    if (mPhase == Phase::Pending && (cur == kGame || cur == kCave)) {
        if (s.day == 0 && !s.debtPaid) {
            start(mPendingAt);
        } else {
            reset(); // a save from a later day: not a run
        }
    }

    if (mPhase != Phase::Running) {
        return;
    }

    if ((cur == kGame || cur == kCave) && s.day >= 0) {
        mDay = s.day;
    }
    if (cur == kGame) {
        mFloor = -1;
    }
    const std::string day = "Day " + std::to_string(mDay + 1);
    if (cur == kCave && s.floor >= 0) {
        // Down a hole: the next sublevel loads (through the Load state) and reports a higher floor.
        if (mCaveSplits && mFloor >= 0 && s.floor > mFloor) {
            split(day + " - Sublevel " + std::to_string(mFloor + 1), now);
        }
        mFloor = s.floor;
    }
    // Out by a geyser: the cave's results screen follows the last sublevel.
    if (mCaveSplits && prev == kCave && cur == kCaveResult && mFloor >= 0) {
        split(day + " - Sublevel " + std::to_string(mFloor + 1), now);
        mFloor = -1;
    }
    if ((cur == kDayEnd || cur == kCaveDayEnd) && prev != cur) {
        split(day, now);
    }
    // The repay cutscene ends the day straight into the ending: the debt is paid (or, on a run
    // that never paid it on the way, every treasure is in).
    if (cur == kEnding && prev != kEnding) {
        finish(now);
    }
}

Ms Timer::elapsed(Ms now) const {
    switch (mPhase) {
    case Phase::Running:
        return now > mStart ? now - mStart : 0;
    case Phase::Finished:
        return mEnd - mStart;
    default:
        return 0;
    }
}

std::optional<bool> Timer::take_finish() {
    auto result = mFinishResult;
    mFinishResult.reset();
    return result;
}

void Timer::start(Ms at) {
    mPhase = Phase::Running;
    mStart = at;
    mDay = 0;
    mFloor = -1;
}

void Timer::reset() {
    mPhase = Phase::Idle;
    mSplits.clear();
    mStart = mEnd = 0;
    mDay = 0;
    mFloor = -1;
    mCheated = false;
    mFinishResult.reset();
}

void Timer::split(std::string name, Ms now) {
    // Two caves on one day would give two "Day 3 - Sublevel 1": number the repeats.
    const std::string base = name;
    for (int n = 2;; ++n) {
        bool taken = false;
        for (const Split& s : mSplits) {
            taken = taken || s.name == name;
        }
        if (!taken) {
            break;
        }
        name = base + " (" + std::to_string(n) + ")";
    }
    Split s;
    s.name = std::move(name);
    s.time = now - mStart;
    if (auto it = mBest.splits.find(s.name); it != mBest.splits.end()) {
        s.bestTime = it->second;
    }
    mSplits.push_back(std::move(s));
    ++mNewSplits;
}

void Timer::finish(Ms now) {
    split("Debt repaid", now);
    mPhase = Phase::Finished;
    mEnd = now;
    const Ms total = mEnd - mStart;
    const bool better = !mCheated && (mBest.empty() || total < mBest.total);
    if (better) {
        Best best;
        best.total = total;
        for (const Split& s : mSplits) {
            best.splits[s.name] = s.time;
        }
        mBest = std::move(best);
    }
    mFinishResult = better;
}

std::string format_time(Ms ms) {
    if (ms < 0) {
        ms = 0;
    }
    const Ms tenths = ms / 100;
    const Ms t = tenths % 10;
    const Ms totalSec = tenths / 10;
    const Ms sec = totalSec % 60;
    const Ms min = (totalSec / 60) % 60;
    const Ms hours = totalSec / 3600;
    char buf[48];
    if (hours > 0) {
        std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld.%lld", static_cast<long long>(hours),
            static_cast<long long>(min), static_cast<long long>(sec), static_cast<long long>(t));
    } else {
        std::snprintf(buf, sizeof buf, "%lld:%02lld.%lld", static_cast<long long>(min),
            static_cast<long long>(sec), static_cast<long long>(t));
    }
    return buf;
}

std::string format_delta(Ms ms) {
    return (ms < 0 ? "\xe2\x88\x92" : "+") + format_time(std::llabs(ms));
}

} // namespace mppm::speedrun
