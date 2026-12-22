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
//   challenge:N[:F]   1P Challenge Mode, course N (1 to 30) picked on the real course select screen
//                     (from floor F on: 1 is the first).
//                     On each floor: list the enemies, knock out the one with The Key, take The Key to
//                     the pod, go down the hole; on the last floor take the geyser to the result.
//   zukan:teki        the Piklopedia (creatures), every entry shown, stepped through with the d-pad.
//   zukan:pellet      the Treasure Hoard, the same.
//   ending:debt       the ending after paying the debt (movie, credits, final results).
//   ending:complete   the ending after collecting every treasure.
//
// MPPM_STORY_ENEMIES=<name> logs every enemy of each area or floor once (`mppm: story: enemy <name>
// health H/MAX attack A`), then has the first enemy of that name (1: the first with an attack value)
// hit the captains through the game's own attack call and logs what it cost them (`mppm: story: hit
// by <name>: captain health X -> Y`). For checking mods that change enemies, such as Hard Mode. Use at
// least 200 MPPM_STORY_TICKS with it: leaving the last floor sooner after the hit stops the game.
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
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "Game/ChallengeGame.h"
#include "Game/generalEnemyMgr.h"
#include "Game/EnemyBase.h"
#include "Game/Entities/BigTreasure.h"
#include "Game/Entities/KingChappy.h"
#include "Game/Entities/PelletItem.h"
#include "Game/Entities/ItemOnyon.h"
#include "Game/Navi.h"
#include "Game/pelletMgr.h"
#include "Game/Data.h"
#include "Screen/Game2DMgr.h"
#include "Screen/screenMgr.h"
#include "Dolphin/pad.h"
#include "p2_host.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

enum Kind { K_None = 0, K_Area, K_Cave, K_Zukan, K_Ending, K_Challenge };

struct Target {
	Kind kind     = K_None;
	int course    = 0;
	int cave      = 0;
	bool enter    = false; // area:C:enter
	int sub       = 0;     // zukan: 0 teki, 1 pellet; ending: 0 debt, 1 complete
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
	} else if (strncmp(v, "challenge:", 10) == 0) {
		t.kind = K_Challenge;
		ok     = parse_int(v + 10, 1, 30, &t.course);
		if (const char* rest = strchr(v + 10, ':')) ok = ok && parse_int(rest + 1, 1, 100, &t.cave) && strchr(rest + 1, ':') == nullptr;
	} else if (strcmp(v, "zukan:teki") == 0 || strcmp(v, "zukan:pellet") == 0) {
		t.kind = K_Zukan;
		t.sub  = strcmp(v, "zukan:pellet") == 0 ? 1 : 0;
		ok     = true;
	} else if (strcmp(v, "ending:debt") == 0 || strcmp(v, "ending:complete") == 0) {
		t.kind = K_Ending;
		t.sub  = strcmp(v, "ending:complete") == 0 ? 1 : 0;
		ok     = true;
	}
	if (!ok) {
		fprintf(stderr,
		        "mppm: story: bad MPPM_STORY_TEST '%s' (area:C[:enter], cave:C:K, challenge:N[:F], zukan:teki|pellet, ending:debt|complete); "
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

const char* vs_state_name(int id)
{
	static const char* const names[] = { "Title", "Load", "Game", "VS", "Result" };
	return (id >= 0 && id < (int)(sizeof(names) / sizeof(names[0]))) ? names[id] : "none";
}

void wait_for(const char* what)
{
	sWaitFor   = what;
	sWaitSince = sReads;
}

void check_wait()
{
	if (sWaitFor != nullptr && sReads - sWaitSince > sTimeout) {
		finish(false, "timed out waiting for %s (state %s)", sWaitFor,
		       sTarget.kind == K_Challenge ? vs_state_name(sLastState) : state_name(sLastState));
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

// ---- per-target drivers, once per pad read -------------------------------------------------------

void drive_area(Game::SingleGameSection* game, int state, PADStatus* st)
{
	if (state == Game::SingleGame::SGS_DayEnd || state == Game::SingleGame::SGS_MainResult) {
		finish(false, "the day ended early (state %s)", state_name(state));
	}
	if (!sEnteredCave && state == Game::SingleGame::SGS_Game) {
		if (sWaitFor != nullptr && strcmp(sWaitFor, "the area") == 0) sWaitFor = nullptr;
		if (sInState % 90 == 30) press(st, PAD_BUTTON_A); // through any message box
		if (sInState < sTicks || movie_busy() || sActionTaken) return;
		if (!sTarget.enter) finish(true, "played %ld reads in course %d", sTicks, sTarget.course);
		Game::ItemCave::Item* cave = first_item<Game::ItemCave::Item>(Game::ItemCave::mgr);
		if (cave == nullptr) finish(false, "no cave entrance in course %d", sTarget.course);
		printf("mppm: story: entering cave %s from course %d\n", cave->mCaveID.getStr(), sTarget.course);
		fflush(stdout);
		sActionTaken       = true;
		game->mCurrentCave = cave; // what openCaveInMenu sets; the cave-in movie starts from it
		game->goCave(cave);
		wait_for("the cave");
		return;
	}
	if (state == Game::SingleGame::SGS_Cave) {
		if (!sEnteredCave) {
			sEnteredCave = true;
			sWaitFor     = nullptr;
		}
		if (sInState >= sTicks / 2) finish(true, "played course %d and entered cave %s", sTarget.course, game->mCaveID.getStr());
	}
}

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

// ---- challenge:N ---------------------------------------------------------------------------------

Game::VsGameSection* sVsSection = nullptr;
bool sKeyDelivered              = false;
bool sKeySeen                   = false;
bool sWayOpen                   = false; // the movie of the hole or the geyser has played
int sBossType                   = -1;

bool is_key(Game::Pellet* pellet)
{
	const char* name = pellet->mConfig != nullptr ? pellet->mConfig->mParams.mName.mData : nullptr;
	return name != nullptr && strcmp(name, "key") == 0;
}

// The Key as a pellet in the room: 0 while an enemy still has it.
Game::Pellet* find_key()
{
	if (Game::PelletItem::mgr == nullptr) return nullptr;
	Iterator<Game::PelletItem::Object> it(Game::PelletItem::mgr);
	CI_LOOP(it)
	{
		if ((*it)->isAlive() && is_key(*it)) return *it;
	}
	return nullptr;
}

bool holds_key(Game::EnemyBase* enemy)
{
	if (enemy->mPelletDropCode.isNull()) return false;
	Game::PelletInitArg arg;
	return Game::pelletMgr->makePelletInitArg(arg, enemy->mPelletDropCode) && arg.mTextIdentifier != nullptr
	    && strcmp(arg.mTextIdentifier, "key") == 0;
}

// The living enemy with The Key; `log` prints every living enemy.
Game::EnemyBase* find_boss(bool log)
{
	Game::EnemyBase* boss = nullptr;
	if (Game::generalEnemyMgr == nullptr) return nullptr;
	GeneralMgrIterator<Game::EnemyBase> it(Game::generalEnemyMgr);
	CI_LOOP(it)
	{
		Game::EnemyBase* enemy = it.getObject();
		if (enemy == nullptr || !enemy->isAlive()) continue;
		const bool key = holds_key(enemy);
		if (key) boss = enemy;
		if (log) {
			const Vector3f pos = enemy->getPosition();
			printf("mppm: story: floor %d enemy %s health %.0f at %.0f %.0f %.0f%s\n", sLastFloor + 1,
			       Game::EnemyInfoFunc::getEnemyName(enemy->getEnemyTypeID(), 0xFFFF), enemy->mHealth, pos.x, pos.y, pos.z,
			       key ? " KEY" : "");
		}
	}
	return boss;
}

void drive_challenge(PADStatus* st)
{
	note_movie();
	const int state = sVsSection->getCurrState()->mId;
	if (state != sLastState) {
		printf("mppm: story: state %s (read %ld)\n", vs_state_name(state), sReads);
		fflush(stdout);
		if (state == Game::VsGame::VGS_Title && sLastState >= 0 && sLastFloor >= 0) finish(false, "went back to the course select");
		sLastState = state;
		sInState   = 0;
	}
	if (state == Game::VsGame::VGS_Title) {
		if (sInState % 90 == 60) press(st, PAD_BUTTON_A); // the course, then one player
		return;
	}
	if (state == Game::VsGame::VGS_Result) {
		if (!sActionTaken || sFloorsDone < sFloorMax) {
			finish(false, "left the course early on floor %d of %d (last movie %s)", sLastFloor + 1, sFloorMax, sLastMovie);
		}
		if (sInState < 600) return; // the result screen has come up and counted
		finish(true, "%d of %d floors, every key taken to the pod, out through the geyser (%s, course cleared: %d)", sFloorsDone,
		       sFloorMax, sVsSection->mCaveInfoFilename, (int)sys->getPlayCommonData()->challenge_checkClear(sTarget.course - 1));
	}
	if (state != Game::VsGame::VGS_Game) return;

	Game::RoomMapMgr* map = static_cast<Game::RoomMapMgr*>(Game::mapMgr);
	if (map == nullptr || map->mCaveInfo == nullptr) return;
	const int floor = sVsSection->getCurrFloor();
	if (floor != sLastFloor) {
		if (sVsSection->mChallengeStageNum != sTarget.course - 1) finish(false, "course %d was opened", sVsSection->mChallengeStageNum + 1);
		sLastFloor    = floor;
		sFloorMax     = map->mCaveInfo->getFloorMax();
		sInState      = 0;
		sActionTaken  = false;
		sKeyDelivered = false;
		sKeySeen      = false;
		sWayOpen      = false;
		sBossType     = -1;
		sWaitFor      = nullptr;
		printf("mppm: story: floor %d of %d loaded (%s, time %.0f)\n", floor + 1, sFloorMax, sVsSection->mCaveInfoFilename,
		       sVsSection->mTimeLimit);
		Game::EnemyBase* boss = find_boss(true);
		if (boss != nullptr) sBossType = boss->getEnemyTypeID();
		fflush(stdout);
		if (boss == nullptr && find_key() == nullptr) finish(false, "nobody has The Key on floor %d of %d", floor + 1, sFloorMax);
	}
	if (sInState % 1800 == 1799 && !sActionTaken) { // what holds a floor up, in case the run times out
		printf("mppm: story: floor %d waits: movie %d (%s), soft pause %d, pause %d, time %.0f\n", floor + 1, (int)movie_busy(), sLastMovie,
		       (int)Game::gameSystem->paused_soft(), (int)Game::gameSystem->paused(), sVsSection->mTimeLimit);
		fflush(stdout);
	}
	if (sInState % 90 == 30) press(st, PAD_BUTTON_A); // through the first-time movies' message boxes
	if (movie_busy()) {
		Game::MovieConfig* config = Game::moviePlayer->mCurrentConfig;
		if (config != nullptr && (config->is("g2F_appear_hole") || config->is("g30_appear_fountain"))) sWayOpen = true;
		return;
	}
	if (sInState < sTicks || sActionTaken || Game::gameSystem->paused_soft()) return;

	if (!sKeyDelivered && sWayOpen) { // the Pikmin carried it in by themselves
		sKeyDelivered = true;
		wait_for("the way out");
	}
	if (!sKeyDelivered) {
		if (sWaitFor == nullptr) wait_for("The Key");
		if (Game::Pellet* key = find_key()) {
			if (!sKeySeen) {
				sKeySeen = true;
				sInState = sTicks - 120; // let it land
				printf("mppm: story: floor %d The Key is out\n", floor + 1);
				fflush(stdout);
				return;
			}
			Game::Onyon* pod = Game::ItemOnyon::mgr->mPod;
			if (pod == nullptr) finish(false, "no pod on floor %d", floor + 1);
			Vector3f pos = pod->getPosition();
			key->setPosition(pos, false);
			Game::PelletGoalStateArg arg(pod);
			key->mPelletSM->transit(key, Game::PELSTATE_Goal, &arg);
			sKeyDelivered = true;
			wait_for("the way out");
			return;
		}
		// Knock the boss out as Pikmin would: damage while the captain is near, so that a buried or
		// sleeping one comes out first.
		Game::EnemyBase* boss = find_boss(false);
		if (boss == nullptr) return; // its death animation
		Game::Navi* navi = Game::naviMgr->getActiveNavi();
		const long waited = sReads - sWaitSince;
		if (waited % 600 == 0) {
			const Vector3f at = boss->getPosition();
			printf("mppm: story: floor %d boss state %d health %.0f at %.0f %.0f %.0f\n", floor + 1, boss->getStateID(), boss->mHealth, at.x,
			       at.y, at.z);
			fflush(stdout);
		}
		if (navi != nullptr && sInState % 240 == 0) {
			Vector3f pos = boss->mHomePosition; // the sleeping and buried ones wake up for a captain there
			pos.x += 40.0f; // the Emperor Bulblax comes up only within 60
			pos.y = Game::mapMgr->getMinY(pos);
			navi->setPosition(pos, false);
		}
		// Nothing can hurt the Emperor Bulblax while he is still in the ground, and he would never come out.
		const bool buried = boss->getEnemyTypeID() == Game::EnemyTypeID::EnemyID_KingChappy
		                 && boss->getStateID() == Game::KingChappy::KINGCHAPPY_HideWait;
		if (sInState % 30 == 0 && !buried) {
			if (boss->getEnemyTypeID() == Game::EnemyTypeID::EnemyID_BigTreasure) {
				Game::BigTreasure::Obj* titan = static_cast<Game::BigTreasure::Obj*>(boss);
				for (int i = 0; i < 4; i++) titan->mTreasureHealth[i] = 0.0f; // its four weapons first
			}
			boss->addDamage(boss->mMaxHealth * 0.1f + 100.0f, 1.0f);
			// The Crawbster can be hurt only after it has rolled into a wall; do not wait for that.
			if (waited > 1800 && boss->mHealth > 0.0f && boss->isEvent(0, Game::EB_Invulnerable)
			    && boss->getEnemyTypeID() == Game::EnemyTypeID::EnemyID_DangoMushi) {
				printf("mppm: story: floor %d boss worn down by hand\n", floor + 1);
				boss->mHealth = 0.0f;
			}
		}
		return;
	}

	if (floor < sFloorMax - 1) {
		Game::ItemHole::Item* hole = first_item<Game::ItemHole::Item>(Game::ItemHole::mgr);
		if (hole == nullptr) finish(false, "no hole on floor %d of %d", floor + 1, sFloorMax);
		if (sInState % 90 != 0 || !sWayOpen) return; // The Key opens it
		sFloorsDone       = floor + 1;
		sVsSection->mHole = hole;
		sActionTaken      = true;
		sVsSection->goNextFloor(hole);
		wait_for("the next floor");
	} else {
		Game::ItemBigFountain::Item* geyser = first_item<Game::ItemBigFountain::Item>(Game::ItemBigFountain::mgr);
		if (geyser == nullptr) finish(false, "no geyser on the last floor (%d)", sFloorMax);
		if (sInState % 90 != 0 || !sWayOpen) return;
		sFloorsDone           = floor + 1;
		sVsSection->mFountain = geyser;
		sActionTaken          = true;
		// VsGameSection::updateCaveMenus after "yes".
		Game::MoviePlayArg arg("s0C_cv_escape", nullptr, sVsSection->mMovieFinishCallback, 0);
		arg.mOrigin        = geyser->getPosition();
		arg.mAngle         = geyser->getFaceDir();
		arg.mDelegateStart = sVsSection->mMovieStartCallback;
		geyser->movie_begin(false);
		Game::moviePlayer->mTargetObject = geyser;
		Game::moviePlayer->play(arg);
		wait_for("the result");
	}
}

} // namespace

extern "C" int p2_story_challenge(void)
{
	return p2_story_active() && sTarget.kind == K_Challenge;
}

extern "C" void p2_story_challenge_select(void* sectionPtr)
{
	if (!p2_story_challenge()) return;
	sVsSection                     = (Game::VsGameSection*)sectionPtr;
	sVsSection->mChallengeStageNum = sTarget.course - 1; // the cursor's first place
	if (sTarget.cave > 0) sVsSection->mCurrentFloor = sTarget.cave - 1;
	wait_for("the first floor");
}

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
	if (!p2_story_active()) return 0;
	static bool sDone = false;
	if (sDone) return 0; // a later return to the file select runs the stock menu
	sDone = true;

	Game::SingleGameSection* game         = (Game::SingleGameSection*)sectionPtr;
	Game::SingleGame::FileState* state     = (Game::SingleGame::FileState*)statePtr;

	// A development save: every course open, every cutscene seen, every Pikmin type known, 40 of each
	// (flowered) in the Onions so that a day never starts in extinction.
	Game::playData->reset();
	Game::playData->setDevelopSetting(true, true);
	const int colors[] = { Game::Blue, Game::Red, Game::Yellow, Game::Purple, Game::White };
	for (int c : colors) Game::playData->mPikiContainer.getCount(c, Game::Flower) = 40;
	Game::gameSystem->mTimeMgr->mDayCount = 10;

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
	sReads++;
	sInState++;

	if (sTarget.kind == K_Challenge) {
		if (sVsSection != nullptr && sVsSection->getCurrState() != nullptr) drive_challenge(st);
		if (sReads > sTimeout * 3 && sVsSection == nullptr) finish(false, "Challenge Mode never started");
		check_wait();
		return;
	}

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
	switch (sTarget.kind) {
	case K_Area: drive_area(game, state, st); break;
	case K_Cave: drive_cave(game, state, st); break;
	case K_Zukan: drive_zukan(game, state, st); break;
	case K_Ending: drive_ending(game, state, st); break;
	default: break;
	}
	check_wait();
}
