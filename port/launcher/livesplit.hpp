#pragma once
// LiveSplit support (interface.speedrunLiveSplit, docs/launcher/SPEEDRUN.md "LiveSplit"): sends the
// speedrun timer's starts, splits, resets and Game Time to LiveSplit's TCP server (Control > Start
// TCP Server in LiveSplit, port 16834 by default). The commands come from livesplit_core.hpp; this
// file owns the connection, which lives on a thread of its own so the game never waits on it.
// Connecting is retried every few seconds while the setting is on; nothing is sent while it is off.

#include "speedrun_core.hpp"

#include <string>

namespace mppm::speedrun::livesplit {

// Once per frame after Timer::update (speedrun::update). Starts, retargets or stops the connection
// from the settings and queues this frame's commands.
void update(const Timer& timer, Ms now);

enum class Status { Off, Connecting, Connected };
Status status();
// "host:port" as connected to, for the settings row.
std::string address();

void shutdown();

// "host:port", "host" (port 16834) or "" (localhost:16834). False when the text is not usable.
bool parse_address(std::string_view text, std::string& host, uint16_t& port);

} // namespace mppm::speedrun::livesplit
