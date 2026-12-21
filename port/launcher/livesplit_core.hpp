#pragma once
// LiveSplit support (interface.speedrunLiveSplit, docs/launcher/SPEEDRUN.md "LiveSplit"): turns the
// speedrun timer's state into LiveSplit Server commands. Pure, so tests/speedrun_test.cpp can check
// the command stream; livesplit.cpp owns the connection.
//
// LiveSplit's own clock keeps Real Time. Game Time is the port's run clock (Timer::elapsed), the
// same time the in-game pill shows: loads count, time the port holds the game does not. LiveSplit is
// told not to advance Game Time itself (pausegametime at each start, so nothing outlasts the run)
// and is sent the run clock instead.
//
//   run starts     reset, starttimer, initgametime, pausegametime, setgametime
//   while running  setgametime every kGameTimeEvery of run time
//   split          setgametime <split time>, split  (one pair per split; the finish is a split too)
//   run abandoned  reset
// A finished run is left as LiveSplit has it, so its time stays up until the next run starts. After a
// reconnect (resync) a run in progress is sent again from its start; a finished one is not.

#include "speedrun_core.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mppm::speedrun {

class LiveSplitFeed {
public:
    static constexpr Ms kGameTimeEvery = 250;

    // Commands for this frame, without line endings. Call once per Timer::update.
    std::vector<std::string> update(const Timer& timer, Ms now);
    // After a reconnect: the next update resends the run in progress (start, splits so far, time).
    void resync();

private:
    Phase mPhase = Phase::Idle;
    size_t mSent = 0;    // splits sent for this run
    Ms mGameTime = -1;   // the last game time sent
    bool mResync = false;
};

// LiveSplit Server's default port (LiveSplit > Control > Start TCP Server).
constexpr uint16_t kLiveSplitPort = 16834;

// "host:port", "[ipv6]:port", "host" (port 16834) or "" (localhost:16834). Spaces around it are
// ignored; a bare IPv6 address (more than one colon) is the host, on the default port. False when
// there is no host or the port is not 1-65535.
bool parse_livesplit_address(std::string_view text, std::string& host, uint16_t& port);

// LiveSplit's time syntax: "H:MM:SS.fff".
std::string livesplit_time(Ms ms);

} // namespace mppm::speedrun
