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
    const bool running = phase == Phase::Running;
    const bool active = running || phase == Phase::Finished;
    const bool wasActive = mPhase == Phase::Running || mPhase == Phase::Finished;

    // A finished run this feed never saw running (LiveSplit was turned on, or connected, after the
    // finish): it is not sent, so LiveSplit keeps whatever it shows rather than a replay of it.
    if (phase == Phase::Finished && !wasActive) {
        mPhase = phase;
        mSent = splits.size();
        mResync = false;
        return out;
    }
    // A resync only resends a run in progress.
    if (mResync && !running) {
        mResync = false;
    }
    // A new run: from nothing, after an abandoned run, or straight after a finished one (the timer
    // goes Finished -> Pending -> Running; a run whose splits vanished was replaced).
    const bool started = running && (mPhase != Phase::Running || splits.size() < mSent);
    if (started || mResync) {
        // Game Time stays paused in LiveSplit for the whole run: only setgametime moves it.
        out.emplace_back("reset");
        out.emplace_back("starttimer");
        out.emplace_back("initgametime");
        out.emplace_back("pausegametime");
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

bool parse_livesplit_address(std::string_view text, std::string& host, uint16_t& port) {
    const auto first = text.find_first_not_of(" \t");
    text = first == std::string_view::npos ? std::string_view{} : text.substr(first, text.find_last_not_of(" \t") - first + 1);
    host = "localhost";
    port = kLiveSplitPort;
    if (text.empty()) {
        return true;
    }
    std::string_view h = text;
    // "[::1]:16834", "host:16834", "host"; a bare IPv6 address has more than one colon.
    if (text.front() == '[') {
        const auto close = text.find(']');
        if (close == std::string_view::npos) {
            return false;
        }
        h = text.substr(1, close - 1);
        text.remove_prefix(close + 1);
        if (!text.empty() && text.front() != ':') {
            return false;
        }
    } else if (const auto colon = text.rfind(':'); colon != std::string_view::npos && text.find(':') == colon) {
        h = text.substr(0, colon);
        text.remove_prefix(colon);
    } else {
        text = {};
    }
    if (!text.empty()) { // ":port"
        text.remove_prefix(1);
        if (text.empty() || text.size() > 5) {
            return false;
        }
        unsigned v = 0;
        for (const char c : text) {
            if (c < '0' || c > '9') {
                return false;
            }
            v = v * 10 + static_cast<unsigned>(c - '0');
        }
        if (v == 0 || v > 65535) {
            return false;
        }
        port = static_cast<uint16_t>(v);
    }
    if (h.empty()) {
        return false;
    }
    host = std::string(h);
    return true;
}

} // namespace mppm::speedrun
