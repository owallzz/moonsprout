/* Challenge Mode courses from mods (docs/mods/README.md section 13): a mod's
 * /user/mppm/challenge/course_NN.json takes the place of course NN in the Challenge list. Host side
 * in port/mods/course.cpp, game side in port/game/challenge_course.cpp. With no such file every
 * function below does nothing or returns its input unchanged.
 *
 * The save keeps the disc's own course: a replaced course has a state of its own (open, no record)
 * that lives until the game is closed and is never written to the memory card. */
#ifndef P2_COURSE_H
#define P2_COURSE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* main(), after p2_mods_mount and before OSInit: reads the course files of the mounted mods and
 * serves the changed Challenge list. A course with a problem is logged and left as on the disc. */
void p2_course_apply(void);

/* 1 when a mod replaced the course at `index` (0-based). */
int p2_course_replaced(int index);

/* PlayCommonData::challenge_get_CourseState: the Game::PlayChallengeGameData::CourseState* of a
 * replaced course, NULL for any other. */
void* p2_course_state(int index);

/* PSGame's scene setup: the music (a file name in conductor.arc) for a floor of a replaced course, by
 * the floor's kind (FloorAlphaType) and depth; NULL for a stock course. The disc's list of music has
 * only the floors of its own courses, and asking it for another one stops the game. */
const char* p2_course_music(int index, int floor, int floorType);

/* JMessage::TProcessor: a message id was looked up and has this code. Remembers the code of a
 * replaced course's name. */
void p2_course_message_id(uint32_t id, uint32_t variant, uint32_t code);

/* JMessage::TProcessor: the text of the message with this code: the mod's name for a replaced
 * course's name (with the stock text's leading format tags), else `stock`. */
const char* p2_course_message_text(uint32_t code, const char* stock);

#ifdef __cplusplus
}
#endif

#endif
