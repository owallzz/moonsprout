// MPPM_FRAME_PERF=<file.csv>: one line per game tick with where its time went, for comparing builds
// and settings (tools/pc/fifo_bench.py runs the scenarios and summarises the files).
//
//   tick, pikmin  the armed pass (one tick of Section::main) and the Pikmin alive in it
//   frame_us      from the end of the previous pass's present to the end of this one's
//   sim_us        BaseGameSection::doUpdate
//   end_us        ending the host frame, including the last wait for the FIFO processor
//   begin_us      beginning the next one: waiting for a free frame slot (render worker, GPU)
//   drain_us      all waits for the FIFO processor (part of it inside end_us)
//   fifo_us       the FIFO processor's own work, on its worker thread or inline
//   batches, bytes, drains   GX command batches, command bytes and waits
//
// The rest of frame_us is the game's own drawing code building GX commands, plus pacing when the
// run is not headless. Main (game) thread only.
#pragma once

#include <aurora/aurora.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace mppm::frame_perf {

struct State {
	std::FILE* file       = nullptr;
	bool checked          = false;
	int64_t frameStart    = 0;
	int64_t simStart      = 0;
	int64_t simNs         = 0;
	int64_t endNs         = 0;
	int64_t beginNs       = 0;
	uint64_t tick         = 0;
	AuroraGxFifoStats last = {};
};
inline State s;

inline bool on()
{
	if (!s.checked) {
		s.checked        = true;
		const char* path = std::getenv("MPPM_FRAME_PERF");
		if (path != nullptr && *path != '\0') {
			s.file = std::fopen(path, "w");
			if (s.file == nullptr) {
				std::fprintf(stderr, "mppm: frame perf: cannot write '%s'\n", path);
			} else {
				aurora_set_gx_fifo_timing(true);
				std::fputs("tick,pikmin,frame_us,sim_us,end_us,begin_us,drain_us,fifo_us,batches,bytes,drains\n", s.file);
			}
		}
	}
	return s.file != nullptr;
}

// Ends the pass: writes its line when it was a tick (`armed`), and starts the next one.
inline void frame(int64_t now, bool armed, int pikmin)
{
	AuroraGxFifoStats st;
	aurora_get_gx_fifo_stats(&st);
	if (armed && s.frameStart != 0) {
		std::fprintf(s.file, "%llu,%d,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%llu,%llu,%llu\n", static_cast<unsigned long long>(s.tick), pikmin,
		             (now - s.frameStart) / 1e3, s.simNs / 1e3, s.endNs / 1e3, s.beginNs / 1e3,
		             (st.drainWaitNs - s.last.drainWaitNs) / 1e3, (st.processNs - s.last.processNs) / 1e3,
		             static_cast<unsigned long long>(st.publishes - s.last.publishes), static_cast<unsigned long long>(st.bytes - s.last.bytes),
		             static_cast<unsigned long long>(st.drains - s.last.drains));
		if (++s.tick % 64 == 0) {
			std::fflush(s.file); // the story test ends the process with _Exit
		}
	}
	s.last       = st;
	s.frameStart = now;
	s.simNs = s.endNs = s.beginNs = 0;
}

} // namespace mppm::frame_perf
