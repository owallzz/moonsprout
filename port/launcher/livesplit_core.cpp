#include "livesplit_core.hpp"

#include <cstdio>

namespace mppm::speedrun {

std::string livesplit_time(Ms ms) {
    if (ms < 0) {
        ms = 0;
    }
    char buf[48];
    std::snprintf(buf, sizeof buf, "%lld:%02lld:%02lld.%03lld", static_cast<long long>(ms / 3600000),
        static_cast<long long>(ms / 60000 % 60), static_cast<long long>(ms / 1000 % 60),
        static_cast<long long>(ms % 1000));
    return buf;
}

void LiveSplitFeed::resync() {
    mResync = true;
}

std::vector<std::string> LiveSplitFeed::update(const Timer& timer, Ms now) {
    std::vector<std::string> out;
    const Phase phase = timer.phase();
    const auto& splits = timer.splits();
    const bool active = phase == Phase::Running || phase == Phase::Finished;
    const bool wasActive = mPhase == Phase::Running || mPhase == Phase::Finished;

    // A new run: from nothing, after an abandoned run, or straight after a finished one (the timer
    // goes Finished -> Pending -> Running; a finished run whose splits vanished was replaced).
    const bool started = (phase == Phase::Running && mPhase != Phase::Running) ||
                         (active && splits.size() < mSent);
    if (mResync && !active) {
        mResync = false;
    }
    if (started || (mResync && active)) {
        out.emplace_back("reset");
        out.emplace_back("starttimer");
        out.emplace_back("alwayspausegametime");
        mSent = 0;
        mGameTime = -1;
        mResync = false;
    } else if (wasActive && !active && mPhase == Phase::Running) {
        out.emplace_back("reset"); // abandoned before the finish
        mSent = 0;
    }
    mPhase = phase;
    if (!active) {
        mGameTime = -1;
        return out;
    }

    for (; mSent < splits.size(); ++mSent) {
        out.emplace_back("setgametime " + livesplit_time(splits[mSent].time));
        out.emplace_back("split");
        mGameTime = splits[mSent].time;
    }
    if (phase == Phase::Running) {
        const Ms t = timer.elapsed(now);
        if (mGameTime < 0 || t - mGameTime >= kGameTimeEvery) {
            out.emplace_back("setgametime " + livesplit_time(t));
            mGameTime = t;
        }
    }
    return out;
}

} // namespace mppm::speedrun
