/* Seeded randomizer (docs/RANDOMIZER.md): the C interface for port/main.cpp, the launcher and the
 * few game hooks (onyonMgr.cpp, genPiki.cpp). Off unless the player turned it on (GAMEPLAY >
 * Randomizer) or the run has a permalink:
 *
 *   --rando PERMALINK | --rando=PERMALINK   MPPM_RANDO=PERMALINK   (0 or off: no randomizer)
 *
 * With it off every function below is a no-op or returns its input unchanged. */
#ifndef P2_RANDO_H
#define P2_RANDO_H

#ifdef __cplusplus
extern "C" {
#endif

/* main(), next to p2_mods_init: reads the flag and the environment. No file access. */
void p2_rando_init(int argc, char** argv);

/* main(), after the standalone start menu and before p2_mods_mount: decides this run's settings
 * (flag, environment or GAMEPLAY > Randomizer; an empty seed is picked and saved) and puts the
 * permalink into the content hash, so the mount reports it. No disc access. Runs once. */
void p2_rando_prepare(void);

/* main(), after p2_mods_mount, before OSInit: reads the story caves from the disc (through the
 * mods' overlay), randomizes them, registers the changed files with Aurora's overlay, writes the
 * spoiler log and logs the permalink. On any failure the game stays stock and the permalink is
 * taken back out of the content hash. Returns 1 when the randomizer is on. Runs once. */
int p2_rando_apply(void);

/* 1 when a race was started or ended since p2_rando_prepare and --rando/MPPM_RANDO was given: the
 * flag counts outside a race only, so the booted game no longer has the content it should. */
int p2_rando_restart_pending(void);

/* The permalink of this run ("" when the randomizer is off). The pointer stays valid. */
const char* p2_rando_permalink(void);

/* Where this run's spoiler log is ("" when none was written). */
const char* p2_rando_spoiler_path(void);

/* Experimental Onion swap: the Onion a map generator should make for `index` (0 blue, 1 red,
 * 2 yellow). Only the wild Onions (afterBoot == 0) move. */
int p2_rando_onyon_index(int index, int afterBoot);

// The game's enemy name at index (gEnemyInfo), or NULL past the end (src/plugProjectYamashitaU/enemyInfo.cpp).
const char* p2_enemy_info_name(int index);

/* The colour wild Pikmin of `color` get (they swap with their Onion). */
int p2_rando_wild_piki_color(int color);

#ifdef __cplusplus
}
#endif

#endif
