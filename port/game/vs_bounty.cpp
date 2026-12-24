// Bounty Swap: the rules (port/include/p2_vs_bounty.h). Host-only file, built into the game library.
//
// All of it is part of the simulation: every player computes the same values from the same inputs. No
// allocation (operator new is the game's heap here); random numbers come from the game's own stream.
#include "Game/Entities/ItemOnyon.h"
#include "Game/EnemyBase.h"
#include "Game/GameSystem.h"
#include "Game/MapMgr.h"
#include "Game/MoviePlayer.h"
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "Game/enemyInfo.h"
#include "Game/gameStat.h"
#include "Game/generalEnemyMgr.h"
#include "Game/pelletMgr.h"
#include "Dolphin/rand.h"
#include "extras.h"
#include "p2_host.h"
#include "p2_vs_paths.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

using Game::EnemyTypeID;

const int kMatchTicks   = 6 * 60 * 30;
const int kExtraTicks   = 60 * 30; // even at the end: this long for either team to get ahead, then a draw
const int kWaveTicks    = 40 * 30;
const int kWarningTicks = 3 * 30;  // from the delivery to the hatching
const f32 kSendSeconds  = 50.0f;   // a sent enemy's life. Such enemies leave no carcass (EnemyBase::kill)
const f32 kSendDistance = 220.0f;  // from the Onion, on the way to the other one
const int kMaxAttackers = 6;       // more wait
const int kMaxWaiting   = 16;
const int kMaxTracked   = 48;
const int kHeapExtra    = 0x180000;

// What can be sent. The first three are the wild ones and have `room` places kept for them; the others are
// sent when the arena has them itself. An enemy that is not here is sent as the wild one of its weight:
// some need a nest or water, or leave the arena.
struct Species {
	int id;
	int room;
	const char* name;
};
const Species kSpecies[] = {
	{ EnemyTypeID::EnemyID_Kochappy, 14, "Dwarf Red Bulborb" },
	{ EnemyTypeID::EnemyID_Frog, 6, "Yellow Wollywog" },
	{ EnemyTypeID::EnemyID_Chappy, 5, "Red Bulborb" },
	{ EnemyTypeID::EnemyID_BlueKochappy, 0, "Dwarf Orange Bulborb" },
	{ EnemyTypeID::EnemyID_YellowKochappy, 0, "Snow Bulborb" },
	{ EnemyTypeID::EnemyID_KumaKochappy, 0, "Dwarf Bulbear" },
	{ EnemyTypeID::EnemyID_Armor, 0, "Cloaking Burrow-nit" },
	{ EnemyTypeID::EnemyID_Tank, 0, "Fiery Blowhog" },
	{ EnemyTypeID::EnemyID_Wtank, 0, "Watery Blowhog" },
};
const int kSpeciesNum = sizeof(kSpecies) / sizeof(kSpecies[0]);
enum { SMALL = 0, MEDIUM = 1, LARGE = 2 };

struct Send {
	int species;
	int ticks; // until it hatches
};
struct Tracked {
	Game::EnemyBase* enemy;
	int species;
	int side; // the half of the map it belongs to; a sent one: the team it attacks. 2 = the middle
	bool sent;
};
struct Match {
	int ticksLeft;
	int extraTicks;
	int waveTicks;
	int wave;
	int waiting[2]; // sends on the way to that team
	Send sends[2][kMaxWaiting];
	int pikmin[2];
	int tracked;
	Tracked enemies[kMaxTracked];
	bool active;
};
Match sMatch;

int match_ticks()
{
	// For tests: MPPM_BOUNTY_TICKS=<ticks> shortens the clock. Online every player needs the same value.
	static const char* const sEnv = getenv("MPPM_BOUNTY_TICKS");
	const int ticks               = sEnv != nullptr ? atoi(sEnv) : 0;
	return ticks > 0 ? ticks : kMatchTicks;
}

bool fighting(Game::EnemyBase* enemy) { return enemy->isAlive() && enemy->mHealth > 0.0f && enemy->mPellet == nullptr; }

int count_enemies(bool sent, int side, int species)
{
	int count = 0;
	for (int i = 0; i < sMatch.tracked; i++) {
		const Tracked& t = sMatch.enemies[i];
		if (t.sent == sent && t.side == side && (species < 0 || t.species == species) && fighting(t.enemy)) count++;
	}
	return count;
}

// The manager reuses an enemy's memory once it is gone, so a new one replaces the old entry.
void track(Game::EnemyBase* enemy, int species, int side, bool sent)
{
	int at = 0;
	while (at < sMatch.tracked && sMatch.enemies[at].enemy != enemy) at++;
	if (at == sMatch.tracked) {
		if (sMatch.tracked == kMaxTracked) return;
		sMatch.tracked++;
	}
	const Tracked entry = { enemy, species, side, sent };
	sMatch.enemies[at]  = entry;
}

Game::EnemyBase* hatch(int species, Vector3f pos, f32 seconds)
{
	const f32 angle = TAU * randFloat();
	pos.x += 30.0f * sinf(angle);
	pos.z += 30.0f * cosf(angle);
	pos.y = Game::mapMgr->getMinY(pos);
	Game::EnemyBirthArg arg;
	arg.mFaceDir         = TAU * randFloat();
	arg.mPosition        = pos;
	arg.mExistenceLength = seconds;
	Game::EnemyBase* enemy = Game::generalEnemyMgr->birth(kSpecies[species].id, arg);
	if (enemy != nullptr) enemy->init(nullptr);
	return enemy;
}

void wild(int species, int side, f32 tug, f32 spread)
{
	Vector3f pos;
	if (!p2_vs_paths_spot(tug, spread, pos)) return;
	Game::EnemyBase* enemy = hatch(species, pos, 0.0f);
	if (enemy != nullptr) track(enemy, species, side, false);
}

// Small ones near both Onions, a medium one further out from the second wave on, a large one in the middle
// from the third. Only what is missing comes, so a side that hunts gets more.
void next_wave()
{
	for (int side = 0; side < 2; side++) {
		const f32 sign = side == 0 ? 1.0f : -1.0f;
		for (int n = count_enemies(false, side, SMALL); n < 3; n++) {
			wild(SMALL, side, 0.45f * sign, 0.15f);
		}
		if (sMatch.wave >= 1 && count_enemies(false, side, MEDIUM) == 0) wild(MEDIUM, side, 0.25f * sign, 0.1f);
	}
	if (sMatch.wave >= 2 && count_enemies(false, 2, LARGE) == 0) wild(LARGE, 2, 0.0f, 0.1f);
	sMatch.wave++;
	printf("mppm: bounty: wave %d, wild: red %d, middle %d, blue %d\n", sMatch.wave, count_enemies(false, 0, -1), count_enemies(false, 2, -1),
	       count_enemies(false, 1, -1));
	fflush(stdout);
}

void hatch_sends()
{
	for (int team = 0; team < 2; team++) {
		if (sMatch.waiting[team] == 0) continue;
		Send& next = sMatch.sends[team][0];
		if (next.ticks > 0) next.ticks--;
		if (next.ticks > 0 || count_enemies(true, team, -1) >= kMaxAttackers) continue;
		const f32 share = kSendDistance / p2_vs_paths_total();
		Vector3f pos;
		if (!p2_vs_paths_at(team == 0 ? share : 1.0f - share, pos)) return;
		Game::EnemyBase* enemy = hatch(next.species, pos, kSendSeconds);
		if (enemy == nullptr) { // all of its kind are out: a small one instead, or wait
			enemy = hatch(SMALL, pos, kSendSeconds);
			if (enemy == nullptr) continue;
			next.species = SMALL;
		}
		enemy->disableEvent(0, Game::EB_Cullable); // it attacks also when nobody is looking
		track(enemy, next.species, team, true);
		printf("mppm: bounty: %s at %s\n", kSpecies[next.species].name, team == 0 ? "red" : "blue");
		fflush(stdout);
		sMatch.waiting[team]--;
		memmove(&sMatch.sends[team][0], &sMatch.sends[team][1], sMatch.waiting[team] * sizeof(Send));
	}
}

} // namespace

int p2_vs_bounty(void)
{
	return Game::gameSystem != nullptr && Game::gameSystem->isVersusMode() && p2_net_vs_rules() == P2_VS_RULES_BOUNTY;
}

void p2_vs_bounty_register(void)
{
	if (!p2_vs_bounty()) return;
	for (int i = 0; i < kSpeciesNum; i++) {
		if (kSpecies[i].room > 0) Game::generalEnemyMgr->addEnemyNum(kSpecies[i].id, (u8)kSpecies[i].room, nullptr);
	}
}

int p2_vs_bounty_heap(int size) { return p2_vs_bounty() ? size + kHeapExtra : size; }

void p2_vs_bounty_reset(void)
{
	const bool active = sMatch.active;
	sMatch            = Match();
	sMatch.active     = active;
	sMatch.ticksLeft  = match_ticks();
}

void p2_vs_bounty_setup(void)
{
	sMatch.active = false;
	if (!p2_vs_bounty()) return;
	p2_vs_bounty_reset();
	sMatch.active = p2_vs_paths_measure();
	printf("mppm: bounty: onions %.0f apart\n", p2_vs_paths_total());
	fflush(stdout);
}

void p2_vs_bounty_tick(Game::VsGameSection* section, Game::VsGame::GameState* state)
{
	if (!p2_vs_bounty() || !sMatch.active) return;
	if (state->mSubState != 0 || !Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive) || Game::gameSystem->paused()
	    || Game::gameSystem->paused_soft() || Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive || state->getLoseCauses(0)
	    || state->getLoseCauses(1)) {
		return;
	}
	sMatch.pikmin[0] = Game::GameStat::getAllPikmins(Game::Red);
	sMatch.pikmin[1] = Game::GameStat::getAllPikmins(Game::Blue);
	if (--sMatch.waveTicks <= 0) {
		sMatch.waveTicks = kWaveTicks;
		next_wave();
	}
	hatch_sends();

	if (sMatch.ticksLeft > 0) {
		sMatch.ticksLeft--;
		return;
	}
	const int red  = sMatch.pikmin[0];
	const int blue = sMatch.pikmin[1];
	if (red != blue) {
		printf("mppm: bounty: %s wins, pikmin %d-%d\n", red > blue ? "red" : "blue", red, blue);
		fflush(stdout);
		state->onBattleFinished(section, red > blue ? 0 : 1, false);
	} else if (++sMatch.extraTicks > kExtraTicks) {
		printf("mppm: bounty: draw, pikmin %d-%d\n", red, blue);
		fflush(stdout);
		state->setLoseCause(0, Game::VsGame::VSLOSE_Finished);
		state->setLoseCause(1, Game::VsGame::VSLOSE_Finished);
	}
}

void p2_vs_bounty_delivered(Game::Pellet* carcass, Game::Onyon* onyon)
{
	if (!p2_vs_bounty() || !sMatch.active) return;
	if (onyon->mOnyonType != ONYON_TYPE_RED && onyon->mOnyonType != ONYON_TYPE_BLUE) return;
	const int target = onyon->mOnyonType == ONYON_TYPE_RED ? 1 : 0;
	const char* name = carcass->mConfig->mParams.mName.mData;
	const int weight = carcass->mConfig->mParams.mMin.mData;
	int species      = weight >= 10 ? LARGE : (weight >= 5 ? MEDIUM : SMALL);
	for (int i = 0; i < kSpeciesNum; i++) {
		if (stricmp(name, Game::EnemyInfoFunc::getEnemyName(kSpecies[i].id, 0xFFFF)) == 0) species = i;
	}
	printf("mppm: bounty: %s delivered %s\n", target == 1 ? "red" : "blue", name);
	fflush(stdout);
	if (sMatch.waiting[target] >= kMaxWaiting) return;
	const Send send                                     = { species, kWarningTicks };
	sMatch.sends[target][sMatch.waiting[target]++] = send;
}

unsigned p2_vs_bounty_hash(unsigned hash)
{
	if (!p2_vs_bounty()) return hash;
	const int state[] = { sMatch.ticksLeft, sMatch.extraTicks, sMatch.waveTicks, sMatch.wave, sMatch.waiting[0], sMatch.waiting[1],
		                  sMatch.sends[0][0].ticks, sMatch.sends[1][0].ticks, sMatch.pikmin[0], sMatch.pikmin[1], sMatch.tracked };
	for (unsigned i = 0; i < sizeof(state) / sizeof(state[0]); i++) {
		hash = (hash ^ (unsigned)state[i]) * 16777619u;
	}
	return hash;
}

Game::EnemyBase* p2_vs_bounty_wild(int team, bool big)
{
	const Tracked* best = nullptr;
	for (int i = 0; i < sMatch.tracked; i++) {
		const Tracked& t = sMatch.enemies[i];
		if (t.sent || !fighting(t.enemy) || (t.side != team && !(big && t.side == 2))) continue;
		if (best == nullptr || (big && t.species > best->species)) best = &t;
	}
	return best != nullptr ? best->enemy : nullptr;
}

extern "C" int p2_vs_bounty_hud(P2BountyHud* out)
{
	if (!p2_vs_bounty() || !sMatch.active) return 0;
	Game::VsGameSection* section = static_cast<Game::VsGameSection*>(Game::gameSystem->getSection());
	if (section == nullptr || section->mCurrentState == nullptr || section->mCurrentState->mId != Game::VsGame::VGS_Game
	    || !Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive) || Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive) {
		return 0;
	}
	out->seconds     = (sMatch.ticksLeft + 29) / 30;
	out->suddenDeath = sMatch.ticksLeft <= 0;
	out->incoming    = -1;
	out->enemy       = "";
	int soonest      = 0;
	for (int team = 0; team < 2; team++) {
		out->pikmin[team]    = sMatch.pikmin[team];
		out->attackers[team] = count_enemies(true, team, -1);
		if (sMatch.waiting[team] > 0 && (out->incoming < 0 || sMatch.sends[team][0].ticks < soonest)) {
			out->incoming = team;
			out->enemy    = kSpecies[sMatch.sends[team][0].species].name;
			soonest       = sMatch.sends[team][0].ticks;
		}
	}
	return 1;
}
