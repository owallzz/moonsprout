#ifndef P2_STORY_H
#define P2_STORY_H

/*
 * Story smoke test (docs/STORY_MATRIX.md): MPPM_STORY_TEST=<target> jumps straight from the title
 * into one part of story mode (an area, a cave floor by floor, the Piklopedia, the ending), drives
 * it with scripted input, and exits with one result line. Off (every hook a no-op) when unset.
 * Host-only: the hooks are PC_ONLY in game code and compiled out of the matching build.
 */

#ifdef __cplusplus
extern "C" {
#endif

struct PADStatus;

/* 1 when MPPM_STORY_TEST names a valid target (read once). */
int p2_story_active(void);
/* 1 for a challenge:N target: the title leaves for Challenge Mode instead of Story. */
int p2_story_challenge(void);
/* TitleState::execChallenge (through p2_net_ch_inject), before the course select opens: puts the
 * cursor on the target's course. `section` is a Game::VsGameSection*. */
void p2_story_challenge_select(void* section);
/* Game::SingleGame::FileState::exec once its menu resources have loaded. With a story target:
 * sets up the play data and moves to the target's state, returns 1. Otherwise returns 0.
 * `section` is a Game::SingleGameSection*, `fileState` a Game::SingleGame::FileState*. */
int p2_story_file_inject(void* section, void* fileState);
/* JUTGamePad::read, after p2_net_exchange: drives the run (scripted input on port 0, the floor
 * descent, the watchdog and the result line). */
void p2_story_pad(struct PADStatus* status);
/* CaveState::exec while the save screen after a hole is up: 1 = take it as answered. */
int p2_story_skip_save(void);

#ifdef __cplusplus
}
#endif

#endif
