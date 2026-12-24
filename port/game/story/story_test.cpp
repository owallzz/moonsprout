// Story smoke test (docs/STORY_MATRIX.md). Host-only file, built into the game library (not in the
// matching build).
//
// MPPM_STORY_TEST=<target> boots the disc, leaves the title for Story, skips the file select, sets
// up a development save (every course open, every cutscene marked seen, Pikmin in the Onions) and
// jumps to the target:
//
//   area:C            above ground in course C (0 Valley of Repose, 1 Awakening Wood, 2 Perplexing
//                     Pool, 3 Wistful Wild): load, play MPPM_STORY_TICKS reads.
//   area:C:enter      the same, then enter the course's first cave through its entrance (the real
//                     cave-in path and movie) and play on its first floor.
//   cave:C:K          cave K (0-based, in the course's caveinfo order) of course C, loaded as a cave
//                     save would load it, then every floor in turn: play, go down the hole (the real
//                     hole-in movie and floor load), and on the last floor take the geyser out to
//                     the cave result screen.
//   zukan:teki        the Piklopedia (creatures), every entry shown, stepped through with the d-pad.
//   zukan:pellet      the Treasure Hoard, the same.
//   ending:debt       the ending after paying the debt (movie, credits, final results).
//   ending:complete   the ending after collecting every treasure.
//   days:N            the whole loop, from the file select on with the save that is on the card (a new
//                     game when there is none): start the file, play, end the day, save, pick an area on
//                     the world map, N times, up to the start of the next day.
//
// MPPM_STORY_ENEMIES=<name> logs every enemy of each area or floor once (`mppm: story: enemy <name>
// health H/MAX attack A`), then has the first enemy of that name (1: the first with an attack value)
// hit the captains through the game's own attack call and logs what it cost them (`mppm: story: hit
// by <name>: captain health X -> Y`). For checking mods that change enemies, such as Hard Mode. Use at
// least 200 MPPM_STORY_TICKS with it: leaving the last floor sooner after the hit stops the game.
//
// MPPM_STORY_COOP=1 connects player 2 (turn game.coopStory on as well) and checks co-op story: the
// screen has to split on every area and floor, and player 2's stick has to move Louie and not Olimar.
// MPPM_STORY_COOP=<reads> also disconnects player 2 that many reads into each area or floor and
// checks that the screen goes back to one player. Lines start with `mppm: story: coop`.
// With area:C:enter each captain gets ten Pikmin and both walk in through the entrance's own menu,
// opened by player 2. MPPM_STORY_COOP_DO=<what>, with area:C, does one thing once player 2 has moved:
//   pause    player 2 opens the pause menu with START and closes it again
//   down0    Olimar is knocked out: player 2 keeps Louie on the whole screen (down1: the reverse)
//   onion    player 2 puts Pikmin from Louie's squad into an Onion through its menu
//   sunset   the day ends, through to the results screen
// MPPM_STORY_DAY1=1, with area:0, starts a new story on its first day instead of the development save.
//
// The run ends with one line, `mppm: story: RESULT <target> PASS|FAIL <detail>`, and exit code 0
// (PASS) or 10 (FAIL: the expected state never came, or the game left it early). A crash ends the
// run as any other crash does (abort, or exit 5 under --headless-ticks). Each state change is
// logged as `mppm: story: state <name> ...` so a failing run shows where it stopped.
#include "Game/SingleGame.h"
#include "Game/SingleGameSection.h"
#include "Game/GameSystem.h"
#include "Game/gamePlayData.h"
#include "Game/gameStages.h"
#include "Game/TimeMgr.h"
#include "Game/MoviePlayer.h"
#include "Game/mapParts.h"
#include "Game/MapMgr.h"
#include "Iterator.h"
#include "Game/Piki.h"
#include "Game/EnemyBase.h"
#include "Game/Interaction.h"
#include "Game/Entities/ItemOnyon.h"
#include "Game/NaviState.h"
#include "Game/PikiState.h"
#include "Game/gameStat.h"
#include "PikiAI.h"
#include "Game/EnemyFunc.h"
#include "Game/generalEnemyMgr.h"
#include "Game/Navi.h"
#include "Game/NaviParms.h"
#include "Game/PikiMgr.h"
#include "Game/Entities/ItemHole.h"
#include "Game/Entities/ItemCave.h"
#include "Game/Entities/ItemBigFountain.h"
#include "Game/Cave/Info.h"
#include "Morimura/Zukan.h"
#include "Screen/Game2DMgr.h"
#include "Screen/screenMgr.h"
#include "Dolphin/pad.h"
#include "Game/MemoryCard/Mgr.h"
#include "System.h"
#include "p2_host.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

enum Kind { K_None = 0, K_Area, K_Cave, K_Zukan, K_Ending, K_Days };

struct Target {
	Kind kind     = K_None;
	int course    = 0;
	int cave      = 0;
	bool enter    = false; // area:C:enter
	int sub       = 0;     // zukan: 0 teki, 1 pellet; ending: 0 debt, 1 complete; days: how many
	char text[64] = { 0 };
};

Target sTarget;
bool sParsed = false;

// Pad reads to play on each area or floor (MPPM_STORY_TICKS), and the most reads to wait for an
// expected state (MPPM_STORY_TIMEOUT). Under --headless-ticks a read is one game frame.
long sTicks   = 900;
long sTimeout = 9000;

long sReads        = 0;  // pad reads since boot
long sInState      = 0;  // reads since the current state (or floor) began
long sWaitSince    = -1; // read at which the current wait began, -1 = none
const char* sWaitFor = nullptr;
int sLastState     = -2;
int sLastFloor     = -1;
int sFloorMax      = 0;
int sFloorsDone    = 0;
bool sActionTaken  = false; // the hole, the geyser or the cave entrance has been taken
bool sEnteredCave  = false; // area:C:enter reached the cave
int sLastZukanId   = -1;
int sZukanSeen     = 0;
int sLastEnding    = -1;

int sCoopEntering = 0;  // Pikmin in both squads when the menu opened
long sCoopArrived = -1; // the read both captains were put at the cave entrance

const char* state_name(int id)
{
	static const char* const names[] = { "File",       "Select",     "Load",   "Game",  "Cave",  "DayEnd",
		                                 "CaveDayEnd", "MainResult", "CaveResult", "Movie", "Zukan", "Ending" };
	return (id >= 0 && id < (int)(sizeof(names) / sizeof(names[0]))) ? names[id] : "none";
}

bool parse_int(const char* s, int lo, int hi, int* out)
{
	if (s == nullptr || *s == '\0') return false;
	char* end = nullptr;
	long v    = strtol(s, &end, 10);
	if (end == nullptr || (*end != '\0' && *end != ':') || v < lo || v > hi) return false;
	*out = (int)v;
	return true;
}

long env_long(const char* name, long fallback)
{
	const char* v = getenv(name);
	if (v == nullptr || *v == '\0') return fallback;
	char* end = nullptr;
	long n    = strtol(v, &end, 10);
	if (end == nullptr || *end != '\0' || n <= 0) {
		fprintf(stderr, "mppm: story: bad %s '%s'; using %ld\n", name, v, fallback);
		return fallback;
	}
	return n;
}

void parse()
{
	if (sParsed) return;
	sParsed       = true;
	const char* v = getenv("MPPM_STORY_TEST");
	if (v == nullptr || *v == '\0') return;
	snprintf(sTarget.text, sizeof(sTarget.text), "%s", v);
	sTicks   = env_long("MPPM_STORY_TICKS", sTicks);
	sTimeout = env_long("MPPM_STORY_TIMEOUT", sTimeout);

	Target t;
	memcpy(t.text, sTarget.text, sizeof(t.text));
	bool ok = false;
	if (strncmp(v, "area:", 5) == 0) {
		t.kind = K_Area;
		ok     = parse_int(v + 5, 0, MAX_LEVELS - 1, &t.course);
		if (ok) {
			const char* rest = strchr(v + 5, ':');
			if (rest != nullptr) {
				t.enter = strcmp(rest, ":enter") == 0;
				ok      = t.enter;
			}
		}
	} else if (strncmp(v, "cave:", 5) == 0) {
		t.kind            = K_Cave;
		const char* colon = strchr(v + 5, ':');
		ok                = colon != nullptr && parse_int(v + 5, 0, MAX_LEVELS - 1, &t.course) && parse_int(colon + 1, 0, 15, &t.cave);
	} else if (strcmp(v, "zukan:teki") == 0 || strcmp(v, "zukan:pellet") == 0) {
		t.kind = K_Zukan;
		t.sub  = strcmp(v, "zukan:pellet") == 0 ? 1 : 0;
		ok     = true;
	} else if (strcmp(v, "ending:debt") == 0 || strcmp(v, "ending:complete") == 0) {
		t.kind = K_Ending;
		t.sub  = strcmp(v, "ending:complete") == 0 ? 1 : 0;
		ok     = true;
	} else if (strncmp(v, "days:", 5) == 0) {
		t.kind = K_Days;
		ok     = parse_int(v + 5, 1, 30, &t.sub);
	}
	if (!ok) {
		fprintf(stderr,
		        "mppm: story: bad MPPM_STORY_TEST '%s' (area:C[:enter], cave:C:K, zukan:teki|pellet, ending:debt|complete, days:N); "
		        "ignored\n",
		        v);
		return;
	}
	sTarget = t;
	printf("mppm: story: target %s, %ld reads per area or floor, timeout %ld reads\n", sTarget.text, sTicks, sTimeout);
	fflush(stdout);
}

[[noreturn]] void finish(bool pass, const char* fmt, ...)
{
	char detail[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(detail, sizeof(detail), fmt, ap);
	va_end(ap);
	printf("mppm: story: RESULT %s %s %s (after %ld reads)\n", sTarget.text, pass ? "PASS" : "FAIL", detail, sReads);
	fflush(stdout);
	fflush(stderr);
	_Exit(pass ? 0 : 10);
}

void wait_for(const char* what)
{
	sWaitFor   = what;
	sWaitSince = sReads;
}

void check_wait()
{
	if (sWaitFor != nullptr && sReads - sWaitSince > sTimeout) {
		finish(false, "timed out waiting for %s (state %s)", sWaitFor, state_name(sLastState));
	}
}

Game::SingleGameSection* story_section()
{
	// ZukanState::init switches the mode to GSM_PIKLOPEDIA while the Piklopedia is open.
	if (Game::gameSystem == nullptr || (!Game::gameSystem->isStoryMode() && Game::gameSystem->mMode != Game::GSM_PIKLOPEDIA)) {
		return nullptr;
	}
	return static_cast<Game::SingleGameSection*>(Game::gameSystem->getSection());
}

bool movie_busy() { return Game::moviePlayer != nullptr && Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive; }

template <typename T, typename M>
T* first_item(M* mgr)
{
	if (mgr == nullptr) return nullptr;
	Iterator<Game::BaseItem> it(mgr);
	it.first();
	return it.isDone() ? nullptr : static_cast<T*>(*it);
}

void press(PADStatus* st, u16 buttons)
{
	st[0].err = PAD_ERR_NONE;
	st[0].button |= buttons;
}

// MPPM_STORY_ENEMIES: see the top of the file.
void log_enemies()
{
	static const char* const sAttacker = getenv("MPPM_STORY_ENEMIES");
	static bool sHit                   = false; // done on this floor
	if (sAttacker == nullptr || Game::generalEnemyMgr == nullptr || Game::naviMgr == nullptr) return;
	if (sInState <= 90) sHit = false;
	if (sInState < 90 || sHit) return;
	const bool any            = strcmp(sAttacker, "1") == 0;
	Game::EnemyBase* attacker = nullptr;
	GeneralMgrIterator<Game::EnemyBase> it(Game::generalEnemyMgr);
	CI_LOOP(it)
	{
		Game::EnemyBase* enemy = it.getObject();
		if (!enemy->isAlive()) continue;
		const f32 attack = enemy->getParms().mAttackDamage.mValue;
		const char* name = Game::EnemyInfoFunc::getEnemyName(enemy->getEnemyTypeID(), 0xFFFF);
		if (sInState == 90) {
			printf("mppm: story: enemy %s health %.2f/%.2f attack %.2f\n", name, enemy->mHealth, enemy->mMaxHealth, attack);
		}
		if (attacker == nullptr && (any ? attack > 0.0f : strcmp(name, sAttacker) == 0)) attacker = enemy;
	}
	// The captains cannot be hurt before the story reunites them, during a movie or just after a hit, so
	// this is tried on every read until it lands. A run that starts in a cave gives them no health.
	Game::Navi* navi = Game::naviMgr->getActiveNavi();
	if (attacker != nullptr && navi != nullptr && !movie_busy()) {
		const f32 full = Game::naviMgr->mNaviParms->mNaviParms.mMaxHealth;
		Iterator<Game::Navi> captains(Game::naviMgr);
		CI_LOOP(captains) { (*captains)->mHealth = full; }
		Game::playData->setDemoFlag(Game::DEMO_Reunite_Captains);
		Game::EnemyFunc::attackNavi(attacker, 1.0e6f, 360.0f, attacker->getParms().mAttackDamage.mValue, nullptr, nullptr);
		if (navi->mHealth != full) {
			sHit = true;
			printf("mppm: story: hit by %s: captain health %.2f -> %.2f\n",
			       Game::EnemyInfoFunc::getEnemyName(attacker->getEnemyTypeID(), 0xFFFF), full, navi->mHealth);
		}
	}
	fflush(stdout);
}

// MPPM_STORY_COOP: see the top of the file. Runs before the target's driver.
bool sCoopSplit = false; // the split came up on this area or floor
bool sCoopMoved = false; // player 2's stick moved Louie
bool sCoopLeft  = false; // the split went away after player 2 left

long coop_reads()
{
	static const long reads = env_long("MPPM_STORY_COOP", 0);
	return reads;
}

void drive_coop(int state, PADStatus* st)
{
	const long reads = coop_reads();
	if (reads <= 0) return;
	const bool playing = state == Game::SingleGame::SGS_Game || state == Game::SingleGame::SGS_Cave;
	const bool leaves  = reads > 1 && playing && sInState >= reads;
	if (!leaves) {
		st[1].err = PAD_ERR_NONE;
	} else {
		memset(&st[1], 0, sizeof(st[1]));
		st[1].err = PAD_ERR_NO_CONTROLLER;
	}
	if (!playing || Game::naviMgr == nullptr) return;
	Game::Navi* olimar = Game::naviMgr->getAt(0);
	Game::Navi* louie  = Game::naviMgr->getAt(1);
	if (olimar == nullptr || louie == nullptr) return;

	static Vector3f sFrom[2];
	static long sStart = -1; // sInState when the stick was first pushed
	if (sInState <= 1) {
		sCoopSplit = sCoopMoved = sCoopLeft = false;
		sStart = -1;
	}
	if (gP2CoopSplit && !sCoopSplit) {
		sCoopSplit = true;
		printf("mppm: story: coop split at read %ld, controllers %d %d\n", sInState, olimar->mController1 != nullptr,
		       louie->mController1 != nullptr);
	}
	if (gP2CoopSplit && !leaves && !movie_busy() && !sCoopMoved) {
		if (sStart < 0) {
			sStart   = sInState;
			sFrom[0] = olimar->getPosition();
			sFrom[1] = louie->getPosition();
		}
		const long t  = sInState - sStart;
		st[1].stickY  = (t / 40) % 2 ? -90 : 90; // there and back, so a wall behind them does not matter
		Vector3f now0 = olimar->getPosition();
		Vector3f now1 = louie->getPosition();
		const f32 d0  = sFrom[0].distance(now0);
		const f32 d1  = sFrom[1].distance(now1);
		if (d1 > 30.0f) {
			sCoopMoved = true;
			printf("mppm: story: coop player 2 moved Louie %.1f (Olimar %.1f)\n", d1, d0);
			if (d0 > 15.0f) finish(false, "player 2's stick moved Olimar %.1f", d0);
		}
	}
	if (leaves && sCoopSplit && !sCoopLeft && !gP2CoopSplit && !movie_busy()) {
		sCoopLeft = true;
		printf("mppm: story: coop back to one player at read %ld, controllers %d %d\n", sInState, olimar->mController1 != nullptr,
		       louie->mController1 != nullptr);
	}
	fflush(stdout);
}

// MPPM_STORY_COOP_DO: true while it is busy (the area must not end yet).
bool drive_coop_action(Game::SingleGameSection* game, PADStatus* st)
{
	static const char* const what = getenv("MPPM_STORY_COOP_DO");
	static long step              = 0; // reads since it began
	static bool done              = false;
	if (coop_reads() <= 0 || what == nullptr || done) return false;
	if (step == 0 && (!sCoopMoved || movie_busy() || !gP2CoopSplit)) return true;
	step++;
	if (step > sTimeout) finish(false, "co-op action %s never finished", what);
	Game::Navi* olimar = Game::naviMgr->getAt(0);
	Game::Navi* louie  = Game::naviMgr->getAt(1);
	if (strcmp(what, "pause") == 0) {
		if (step == 30) st[1].button |= PAD_BUTTON_START;
		// The menu loads in real time, so closing it is tried until it has opened far enough.
		if (step >= 200 && step % 40 == 0 && Game::gameSystem->paused()) st[1].button |= PAD_BUTTON_START;
		if (step == 150 && !Game::gameSystem->paused()) finish(false, "player 2's START did not pause");
		if (step > 200 && step % 40 == 39 && !Game::gameSystem->paused()) {
			if (!gP2CoopSplit) finish(false, "the split did not survive the pause menu");
			done = true;
		}
	} else if (strncmp(what, "down", 4) == 0) {
		const int down = what[4] == '1' ? 1 : 0;
		if (step == 1) Game::naviMgr->getAt(down)->addDamage(1.0e6f, true);
		if (step > 60 && !movie_busy() && !gP2CoopSplit) {
			Game::Navi* up    = down ? olimar : louie;
			Controller* owner = down ? game->mControllerP1 : game->mControllerP2;
			if (up->mController1 != owner) return true; // the camera is still moving over
			if (Game::naviMgr->getAt(down)->mController1 != nullptr) finish(false, "the captain who is down has a controller");
			done = true;
		}
	} else if (strcmp(what, "onion") == 0) {
		static int stored = 0;
		if (step == 1) {
			Iterator<Game::Piki> it(Game::pikiMgr);
			CI_LOOP(it)
			{
				Game::InteractFue call(louie, false, true);
				if ((*it)->isAlive() && (*it)->getKind() == Game::Red) (*it)->stimulate(call);
			}
		}
		if (step == 90) {
			stored = Game::playData->mPikiContainer.getColorSum(Game::Red);
			Game::NaviContainerArg arg(Game::ItemOnyon::mgr->getOnyon(ONYON_TYPE_RED));
			louie->mFsm->transit(louie, Game::NSID_Container, &arg);
			if (!Game::gameSystem->mIsFrozen) finish(false, "the Onion menu did not open");
		}
		// Hold the stick up (into the Onion), then confirm; the menu loads in real time, so go round again.
		if (step > 90 && Game::gameSystem->mIsFrozen) {
			if (step % 200 < 150) st[1].stickY = 100;
			if (step % 200 == 180) st[1].button |= PAD_BUTTON_A;
		}
		if (step > 200 && !Game::gameSystem->mIsFrozen && Game::playData->mPikiContainer.getColorSum(Game::Red) > stored) done = true;
	} else if (strcmp(what, "sunset") == 0) {
		if (step == 1) Game::gameSystem->mTimeMgr->setEndTime();
		if (step == 2) Game::gameSystem->mTimeMgr->mCurrentTimeOfDay += 0.01f;
	} else {
		finish(false, "bad MPPM_STORY_COOP_DO '%s'", what);
	}
	if (done) {
		printf("mppm: story: coop action %s done after %ld reads\n", what, step);
		fflush(stdout);
	}
	return !done;
}

// area:C:enter in co-op: ten Pikmin for each captain, both at the entrance, and the entrance's menu.
// Returns true once the menu is open: called Pikmin take a moment to join.
bool coop_enter_cave(Game::SingleGameSection* game, Game::ItemCave::Item* cave)
{
	static int given[2] = { 0, 0 };
	static long called  = -1;
	if (called < 0) {
		called = sInState;
		Iterator<Game::Piki> it(Game::pikiMgr);
		CI_LOOP(it)
		{
			Game::Piki* piki = *it;
			const int to     = given[0] < 10 ? 0 : 1;
			if (!piki->isAlive() || given[to] >= 10) continue;
			Game::InteractFue call(Game::naviMgr->getAt(to), false, true);
			piki->stimulate(call);
			if (piki->mNavi == Game::naviMgr->getAt(to)) given[to]++;
		}
	}
	if (sInState - called < 70) return false; // clear of player 1's A press in drive_area
	if (sCoopArrived >= 0) {
		// Seeing a cave for the first time plays a scene; the squads have to come through it.
		if (movie_busy() || !gP2CoopSplit) sCoopArrived = sInState;
		if (sInState - sCoopArrived < 60) return false;
	} else {
		sCoopArrived = sInState;
		Vector3f pos = cave->getPosition();
		pos.x += 60.0f;
		Game::naviMgr->getAt(0)->setPosition(pos, false);
		pos.x += 30.0f;
		Game::naviMgr->getAt(1)->setPosition(pos, false);
		// Their squads with them: Pikmin left far behind drop out.
		Iterator<Game::Piki> squad(Game::pikiMgr);
		CI_LOOP(squad)
		{
			Game::Piki* piki = *squad;
			if (!piki->isAlive() || piki->getCurrActionID() != PikiAI::ACT_Formation || piki->mNavi == nullptr) continue;
			Vector3f by = piki->mNavi->getPosition();
			by.x += 20.0f;
			piki->setPosition(by, false);
		}
		return false;
	}
	p2_coop_menu_from(NAVIID_Louie);
	game->openCaveInMenu(cave, NAVIID_Louie);
	int entering  = 0;
	int squads[2] = { 0, 0 }; // now: a few may have dropped out on the way
	Iterator<Game::Piki> it2(Game::pikiMgr);
	CI_LOOP(it2)
	{
		Game::Piki* piki = *it2;
		if (!piki->isAlive()) continue;
		if (piki->isFPFlag(Game::FPFLAGS_PikiEnteringCave)) entering++;
		const int id = piki->getStateID();
		if (piki->getCurrActionID() == PikiAI::ACT_Formation && piki->mNavi != nullptr && id != Game::PIKISTATE_Flying
		    && id != Game::PIKISTATE_HipDrop) {
			squads[piki->mNavi->mNaviIndex]++;
		}
	}
	printf("mppm: story: coop squads %d and %d, %d Pikmin enter the cave\n", squads[0], squads[1], entering);
	fflush(stdout);
	if (squads[0] == 0 || squads[1] == 0) finish(false, "a captain lost their squad on the way (%d, %d)", squads[0], squads[1]);
	if (entering != squads[0] + squads[1]) finish(false, "the partner's squad was left behind");
	sCoopEntering = entering;
	return true;
}

// Called when an area or floor has been played for its ticks.
void check_coop()
{
	const long reads = coop_reads();
	if (reads <= 0) return;
	if (!sCoopSplit) finish(false, "co-op never split the screen");
	if (!sCoopMoved) finish(false, "player 2's stick never moved Louie");
	if (reads > 1 && !sCoopLeft) finish(false, "still split after player 2 left");
}

// ---- per-target drivers, once per pad read -------------------------------------------------------

// The demo (movie) last seen playing, so that an early exit says why (s05_pikminzero extinction,
// s03_orimadown captain down, s0B_cv_escape escape, ...).
char sLastMovie[32] = "none";

void note_movie()
{
	if (Game::moviePlayer == nullptr || Game::moviePlayer->mDemoState == Game::DEMOSTATE_Inactive) return;
	Game::MovieConfig* config = Game::moviePlayer->mCurrentConfig;
	const char* name          = config != nullptr ? config->mParam.mDemoName.mData : nullptr;
	if (name == nullptr || strcmp(name, sLastMovie) == 0) return;
	snprintf(sLastMovie, sizeof(sLastMovie), "%s", name);
	printf("mppm: story: movie %s\n", sLastMovie);
	fflush(stdout);
}

void drive_area(Game::SingleGameSection* game, int state, PADStatus* st)
{
	const char* action = getenv("MPPM_STORY_COOP_DO");
	if (action != nullptr && strcmp(action, "sunset") == 0 && coop_reads() > 0
	    && (state == Game::SingleGame::SGS_DayEnd || state == Game::SingleGame::SGS_MainResult)) {
		note_movie();
		if (state == Game::SingleGame::SGS_MainResult && sInState >= 60) {
			if (gP2CoopSplit) finish(false, "still split on the results screen");
			finish(true, "the day ended in co-op");
		}
		return;
	}
	if (state == Game::SingleGame::SGS_DayEnd || state == Game::SingleGame::SGS_MainResult) {
		finish(false, "the day ended early (state %s)", state_name(state));
	}
	note_movie();
	if (!sEnteredCave && state == Game::SingleGame::SGS_Game) {
		if (sWaitFor != nullptr && strcmp(sWaitFor, "the area") == 0) sWaitFor = nullptr;
		if (coop_reads() > 0 && sActionTaken) {
			// The entrance's menu belongs to player 2, who opened it.
			if (sInState % 60 == 30) st[1].button |= PAD_BUTTON_A;
			return;
		}
		if (drive_coop_action(game, st)) return;
		if (sInState % 90 == 30 && (sCoopArrived < 0 || movie_busy())) press(st, PAD_BUTTON_A); // through any message box
		if (sInState < sTicks || movie_busy() || sActionTaken) return;
		// The scenes of a first day can outlast the ticks; player 2 still gets time to move.
		if (coop_reads() > 0 && !sCoopMoved && sInState < sTimeout) return;
		check_coop();
		if (!sTarget.enter) finish(true, "played %ld reads in course %d", sTicks, sTarget.course);
		Game::ItemCave::Item* cave = first_item<Game::ItemCave::Item>(Game::ItemCave::mgr);
		if (cave == nullptr) finish(false, "no cave entrance in course %d", sTarget.course);
		if (coop_reads() > 0 && !coop_enter_cave(game, cave)) return;
		printf("mppm: story: entering cave %s from course %d\n", cave->mCaveID.getStr(), sTarget.course);
		fflush(stdout);
		sActionTaken       = true;
		if (coop_reads() > 0) {
			wait_for("the cave");
			return;
		}
		game->mCurrentCave = cave; // what openCaveInMenu sets; the cave-in movie starts from it
		game->goCave(cave);
		wait_for("the cave");
		return;
	}
	if (state == Game::SingleGame::SGS_Cave) {
		if (!sEnteredCave) {
			sEnteredCave = true;
			sWaitFor     = nullptr;
			const int inside = Game::GameStat::getMapPikmins(Game::AllPikminCalcs);
			printf("mppm: story: %d Pikmin in the cave, captains' health %.0f %.0f\n", inside, Game::naviMgr->getAt(0)->mHealth,
			       Game::naviMgr->getAt(1)->mHealth);
			fflush(stdout);
			if (coop_reads() > 0 && inside != sCoopEntering) finish(false, "%d Pikmin came into the cave, not %d", inside, sCoopEntering);
		}
		if (coop_reads() > 0 && sInState % 90 == 30) press(st, PAD_BUTTON_A);
		// Co-op: the floor's opening scene plays full screen first.
		if (coop_reads() > 0 && sInState < sTicks * 3 && (movie_busy() || !sCoopMoved || (coop_reads() > 1 && !sCoopLeft))) return;
		if (sInState >= sTicks / 2) check_coop(), finish(true, "played course %d and entered cave %s", sTarget.course, game->mCaveID.getStr());
	}
}

void drive_cave(Game::SingleGameSection* game, int state, PADStatus* st)
{
	note_movie();
	if (state == Game::SingleGame::SGS_CaveResult) {
		if (!sActionTaken || sFloorsDone < sFloorMax) {
			finish(false, "left the cave early on floor %d of %d (last movie %s)", sLastFloor + 1, sFloorMax, sLastMovie);
		}
		if (sInState >= 60) finish(true, "%d of %d floors, out through the geyser", sFloorsDone, sFloorMax);
		return;
	}
	if (state != Game::SingleGame::SGS_Cave) return;

	Game::RoomMapMgr* map = static_cast<Game::RoomMapMgr*>(Game::mapMgr);
	if (map == nullptr || map->mCaveInfo == nullptr) return;
	const int floor = game->getCurrFloor();
	if (floor != sLastFloor) {
		sLastFloor   = floor;
		sFloorMax    = map->mCaveInfo->getFloorMax();
		sInState     = 0;
		sActionTaken = false;
		sWaitFor     = nullptr;
		printf("mppm: story: floor %d of %d loaded (cave %s, sublevel %d)\n", floor + 1, sFloorMax, game->mCaveID.getStr(), map->mSublevel);
		fflush(stdout);
	}
	if (sInState % 90 == 30) press(st, PAD_BUTTON_A);
	if (sInState < sTicks || sActionTaken || movie_busy()) return;
	check_coop();

	sFloorsDone = floor + 1;
	if (floor < sFloorMax - 1) {
		Game::ItemHole::Item* hole = first_item<Game::ItemHole::Item>(Game::ItemHole::mgr);
		if (hole == nullptr) finish(false, "no hole on floor %d of %d", floor + 1, sFloorMax);
		Game::playData->setSaveFlag(Game::STORYSAVE_Cave, nullptr);
		game->mHole  = hole;
		sActionTaken = true;
		game->goNextFloor(hole);
		wait_for("the next floor");
	} else {
		Game::ItemBigFountain::Item* geyser = first_item<Game::ItemBigFountain::Item>(Game::ItemBigFountain::mgr);
		if (geyser == nullptr) finish(false, "no geyser on the last floor (%d)", sFloorMax);
		game->mFountain = geyser;
		sActionTaken    = true;
		game->goMainMap(geyser);
		wait_for("the cave result");
	}
}

void drive_zukan(Game::SingleGameSection* game, int state, PADStatus* st)
{
	// The Piklopedia is entered from the world map, as the player does (straight from the file
	// select its load never finishes).
	if (state == Game::SingleGame::SGS_Select) {
		if (sInState >= 300 && !sActionTaken) {
			sActionTaken = true;
			Game::SingleGame::ZukanStateArg arg;
			arg.mZukanType = sTarget.sub == 0 ? Game::SingleGame::ZukanType_Enemy : Game::SingleGame::ZukanType_Item;
			arg.mCourseID  = 0;
			game->mCurrentState->transit(game, Game::SingleGame::SGS_Zukan, &arg);
		}
		return;
	}
	if (state != Game::SingleGame::SGS_Zukan) return;
	if (sWaitFor != nullptr) sWaitFor = nullptr;
	const int id = sTarget.sub == 0 ? Screen::gGame2DMgr->getZukanEnemyCurrSelectId() : Screen::gGame2DMgr->getZukanItemCurrSelectId();
	static bool sSeenIds[1024];
	if (id != sLastZukanId) {
		sLastZukanId = id;
		if (id >= 0 && id < 1024 && !sSeenIds[id]) {
			sSeenIds[id] = true;
			sZukanSeen++; // distinct entries
		}
		printf("mppm: story: piklopedia entry %d\n", id);
		fflush(stdout);
	}
	// Scroll down the list with the main stick held down: zukan2D moves the selection on
	// Controller::ANALOG_DOWN (held), not on the d-pad. B would leave the Piklopedia.
	if (sInState > 120) {
		st[0].err    = PAD_ERR_NONE;
		st[0].stickY = -100;
	}
	// Done at the end of the list (no new entry for 600 reads), or at the budget.
	static long sLastNew      = 0;
	static int sSeenAtLastNew = 0;
	if (sZukanSeen != sSeenAtLastNew) {
		sSeenAtLastNew = sZukanSeen;
		sLastNew       = sInState;
	}
	const bool atEnd = sInState > 240 && sInState - sLastNew > 600;
	if (atEnd || sInState >= sTicks * 20) {
		if (sZukanSeen < 10) finish(false, "only %d entries shown", sZukanSeen);
		finish(true, "%d entries shown%s", sZukanSeen, atEnd ? ", end of the list" : " (budget reached)");
	}
}

void drive_days(Game::SingleGameSection* game, int state, PADStatus* st)
{
	static int sDays     = 0;
	static bool sEnding  = false;
	static int sPrevious = -1;
	if (state != sPrevious) {
		sPrevious = state;
		if (state == Game::SingleGame::SGS_DayEnd) sDays++;
		if (state == Game::SingleGame::SGS_Game) {
			sEnding = false;
			printf("mppm: story: day %d in course %d, %d days played\n", (int)Game::gameSystem->mTimeMgr->mDayCount + 1,
			       game->mCurrentCourseInfo->mCourseIndex, sDays);
			fflush(stdout);
		}
		wait_for("the next step of the day");
	}
	note_movie();
	if (state != Game::SingleGame::SGS_Game) {
		// Yes, the first file, the first area: what A does on each of these screens.
		if (sInState > 100 && sInState % 50 == 0) press(st, state == Game::SingleGame::SGS_Movie ? PAD_BUTTON_START : PAD_BUTTON_A);
		// "Create a game file?" on an empty card starts on No.
		if (state == Game::SingleGame::SGS_File && sInState > 100 && sInState % 50 >= 30 && sInState % 50 < 36
		    && sys->mCardMgr->checkStatus() != Game::MemoryCard::Mgr::MCS_Ready) {
			st[0].err    = PAD_ERR_NONE;
			st[0].stickX = -100;
		}
		return;
	}
	if (sInState % 90 == 30) press(st, PAD_BUTTON_A); // through any message box
	if (sInState < sTicks || movie_busy() || sEnding) return;
	if (coop_reads() > 0 && !sCoopMoved && sInState < sTimeout) return;
	check_coop();
	if (sDays >= sTarget.sub) finish(true, "%d days, saved each evening, now day %d", sDays, (int)Game::gameSystem->mTimeMgr->mDayCount + 1);
	sEnding = true;
	Game::gameSystem->mTimeMgr->setEndTime();
	Game::gameSystem->mTimeMgr->mCurrentTimeOfDay += 0.01f;
}

void drive_ending(Game::SingleGameSection* game, int state, PADStatus* st)
{
	// The ending is entered from a loaded area, as the repay demo does at the end of a day
	// (MainGameState::exec, RDS_GoToPayDebt / RDS_GameComplete): it clears the game heap first.
	if (state == Game::SingleGame::SGS_Game && !sActionTaken) {
		if (sInState < 300 || movie_busy()) return;
		sActionTaken = true;
		Game::pikiMgr->forceEnterPikmins(false);
		game->saveToGeneratorCache(game->mCurrentCourseInfo);
		game->advanceDayCount();
		Game::gameSystem->setPause(false, "story-test", 3);
		Game::SingleGame::EndingArg arg(sTarget.sub == 1 ? Game::SingleGame::EndingState::Ending_IsComplete : 0);
		game->mCurrentState->transit(game, Game::SingleGame::SGS_Ending, &arg);
		return;
	}
	if (state != Game::SingleGame::SGS_Ending) {
		if (sLastEnding >= 0) finish(false, "left the ending for state %s", state_name(state));
		return;
	}
	if (sWaitFor != nullptr) sWaitFor = nullptr;
	const int status = static_cast<Game::SingleGame::EndingState*>(game->mCurrentState)->mStatus;
	if (status != sLastEnding) {
		sLastEnding = status;
		printf("mppm: story: ending step %d\n", status);
		fflush(stdout);
	}
	if (sInState % 90 == 45) press(st, PAD_BUTTON_A);
	if (sInState >= sTicks * 4) finish(true, "ending reached step %d", sLastEnding);
}

} // namespace

extern "C" int p2_story_active(void)
{
	parse();
	return sTarget.kind != K_None;
}

// The save screen between floors (and after the cave entrance, for area:C:enter) is taken as answered, but only once it has finished loading:
// leaving for SGS_Load while it still loads panics in Screen::Mgr::reset ("can't reset", the
// lockout-skip crash).
extern "C" int p2_story_skip_save(void)
{
	if (!p2_story_active() || !(sTarget.kind == K_Cave || (sTarget.kind == K_Area && sTarget.enter))) return 0;
	return Screen::gGame2DMgr != nullptr && !Screen::gGame2DMgr->mScreenMgr->isCurrentSceneLoading();
}

extern "C" int p2_story_file_inject(void* sectionPtr, void* statePtr)
{
	if (!p2_story_active() || sTarget.kind == K_Days) return 0;
	static bool sDone = false;
	if (sDone) return 0; // a later return to the file select runs the stock menu
	sDone = true;

	Game::SingleGameSection* game         = (Game::SingleGameSection*)sectionPtr;
	Game::SingleGame::FileState* state     = (Game::SingleGame::FileState*)statePtr;

	// A development save: every course open, every cutscene seen, every Pikmin type known, 40 of each
	// (flowered) in the Onions so that a day never starts in extinction.
	Game::playData->reset();
	const bool dayOne = getenv("MPPM_STORY_DAY1") != nullptr;
	if (!dayOne) Game::playData->setDevelopSetting(true, true);
	const int colors[] = { Game::Blue, Game::Red, Game::Yellow, Game::Purple, Game::White };
	if (!dayOne) for (int c : colors) Game::playData->mPikiContainer.getCount(c, Game::Flower) = 40;
	Game::gameSystem->mTimeMgr->mDayCount = dayOne ? 0 : 10;

	switch (sTarget.kind) {
	case K_Area: {
		game->mCurrentCourseInfo = Game::stageList->getCourseInfo(sTarget.course);
		if (game->mCurrentCourseInfo == nullptr) finish(false, "no course %d", sTarget.course);
		game->mDisplayWiper = game->mWipeInFader;
		game->mWipeInFader->start(4.0f);
		Game::SingleGame::LoadArg arg(Game::SingleGame::MapEnter_NewDay, false, true, false);
		state->transit(game, Game::SingleGame::SGS_Load, &arg);
		wait_for("the area");
		break;
	}
	case K_Cave: {
		Game::CourseInfo* info = Game::stageList->getCourseInfo(sTarget.course);
		if (info == nullptr) finish(false, "no course %d", sTarget.course);
		if (sTarget.cave >= info->getCaveNum()) finish(false, "course %d has %d caves", sTarget.course, info->getCaveNum());
		ID32 id(info->getCaveID_FromIndex(sTarget.cave));
		printf("mppm: story: cave %s (%s) of course %d\n", id.getStr(), info->getCaveinfoFilename_FromID(id), sTarget.course);
		fflush(stdout);
		Game::playData->setCurrentCourse(sTarget.course);
		Game::playData->setCurrentCave(id, 0);
		Game::CaveSaveData& save = Game::playData->mCaveSaveData;
		save.mIsInCave           = true;
		save.mCourseIdx          = sTarget.course;
		save.mCavePikis.clear();
		const int caveColors[] = { Game::Blue, Game::Red, Game::Yellow };
		for (int c : caveColors) save.mCavePikis.getCount(c, Game::Flower) = 33; // 99, the field limit is 100

		game->mCurrentCourseInfo = info;
		game->mCurrentFloor      = 0;
		game->mCaveIndex         = id.getID();
		game->mInCave            = true;
		game->mCaveID            = id;
		strcpy(game->mCaveFilename, info->getCaveinfoFilename_FromID(id));
		game->loadMainMapSituation();
		Game::SingleGame::LoadArg arg(Game::SingleGame::MapEnter_NewDay, true, true, false);
		state->transit(game, Game::SingleGame::SGS_Load, &arg);
		wait_for("the first floor");
		break;
	}
	case K_Zukan: {
		Morimura::TZukanBase::mShowAllObjects = true;
		state->transit(game, Game::SingleGame::SGS_Select, nullptr); // the world map; see drive_zukan
		wait_for("the Piklopedia");
		break;
	}
	case K_Ending: {
		// Valley of Repose first; drive_ending moves from there to the ending.
		Game::playData->setStoryFlag(Game::STORY_DebtPaid);
		game->mCurrentCourseInfo = Game::stageList->getCourseInfo(0);
		game->mDisplayWiper      = game->mWipeInFader;
		game->mWipeInFader->start(4.0f);
		Game::SingleGame::LoadArg arg(Game::SingleGame::MapEnter_NewDay, false, true, false);
		state->transit(game, Game::SingleGame::SGS_Load, &arg);
		wait_for("the ending");
		break;
	}
	default:
		return 0;
	}
	return 1;
}

extern "C" void p2_story_pad(PADStatus* st)
{
	if (!p2_story_active() || st == nullptr) return;
	// Online every machine runs this driver on the pads both players sent: it must count ticks, not reads.
	if (p2_net_story() && (!p2_net_session_active() || p2_net_nonsim() > 0)) return;
	sReads++;
	sInState++;

	Game::SingleGameSection* game = story_section();
	if (game == nullptr || game->mCurrentState == nullptr) {
		if (sReads > sTimeout * 3) finish(false, "story mode never started");
		check_wait();
		return;
	}
	const int state = game->mCurrentState->mId;
	if (state != sLastState) {
		printf("mppm: story: state %s (read %ld)\n", state_name(state), sReads);
		fflush(stdout);
		sLastState = state;
		sInState   = 0;
	}
	if (state == Game::SingleGame::SGS_Game || state == Game::SingleGame::SGS_Cave) log_enemies();
	drive_coop(state, st);
	switch (sTarget.kind) {
	case K_Area: drive_area(game, state, st); break;
	case K_Cave: drive_cave(game, state, st); break;
	case K_Zukan: drive_zukan(game, state, st); break;
	case K_Ending: drive_ending(game, state, st); break;
	case K_Days: drive_days(game, state, st); break;
	default: break;
	}
	check_wait();
}
