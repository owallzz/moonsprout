/* 2-Player Battle arenas added by a mod (docs/mods/README.md, "Adding Battle arenas").
 *
 * The disc's stage list (/user/Abe/vs/stages.txt) and its limit of 10 stay as they are. A mod's
 * /user/mppm/vs/arenas.json adds arenas after that list. An added arena's course id
 * (VsGame::StageData::mIndex2D) is P2_VS_DISC_COURSES + its place in the list; the id picks its
 * picture on the stage select, its name and its title card.
 *
 * With no such mod p2_vs_arena_count() is 0 and every hook does what the stock game does. */
#ifndef P2_VS_ARENAS_H
#define P2_VS_ARENAS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define P2_VS_DISC_COURSES 10
#define P2_VS_NAME_MESSAGE 9990 /* message id of the added names (variant = place in the list); not on the disc */

typedef struct P2VsArena {
	const char* name;
	const char* cave;    /* file in user/Mukki/mapunits/caveinfo/ */
	const char* layout;  /* file in user/Abe/vs/ */
	const void* picture; /* a checked .bti in port-owned memory, NULL = none */
	int spicy, bitter, marbles, seconds;
} P2VsArena;

/* ---- port/mods/mods.cpp. Fixed once p2_mods_mount has run. ---- */
int p2_vs_arena_count(void);
const P2VsArena* p2_vs_arena(int index); /* NULL when there is none */

/* ---- port/game/vs_arenas.cpp: hooks for src/ ---- */
/* VsGameSection::loadVsStageList, after the disc's list is read: appends the arenas. */
void p2_vs_arenas_append(void* vsGameSection);
/* An added arena's name when the message id is one of ours, else NULL. */
const char* p2_vs_arena_message(uint32_t message, uint32_t variant);
/* "9990_NN" as the number the 2D code keeps message ids in; 0 when `course` is not an added arena. */
uint64_t p2_vs_arena_name_id(int course);
/* The place in the list for a cave id 'vsNN' (NN >= 10) of an added arena, else -1. */
int p2_vs_arena_from_cave_id(uint32_t caveId);

/* BaseGameSection, once a battle's layout file is read. On the disc's stages the right stick picks the
 * layout, and held left it makes a random map of the same pieces. An added arena is its layout, so
 * there "left" means nothing, and a chance of 1.0 is always (the game's draw can miss it). */
void p2_vs_arena_layout(void* vsGameSection, void* editMapUnit);
/* RandMapMgr::create in a battle, once the pieces are placed: logs which stage was built from which
 * files ("mppm: battle map: ..."; every piece too with MPPM_BATTLE_MAP_LOG=1). An added arena
 * whose layout names pieces it doesn't have stops the game instead of playing another map. */
void p2_vs_map_built(void* mapUnitGenerator);

#ifdef __cplusplus
}
#endif

#endif /* P2_VS_ARENAS_H */
