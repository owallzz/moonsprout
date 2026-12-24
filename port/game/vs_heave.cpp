// Heave: the rules (port/include/p2_vs_heave.h). Host-only file, built into the game library.
//
// All of it is part of the simulation: every player computes the same values from the same inputs. No
// allocation (operator new is the game's heap here) and no random numbers of its own.
#include "Game/Entities/ItemOnyon.h"
#include "Game/GameSystem.h"
#include "Game/MapMgr.h"
#include "Game/MoviePlayer.h"
#include "Game/Piki.h"
#include "Game/PikiMgr.h"
#include "Game/Stickers.h"
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "Game/pelletMgr.h"
#include "Game/Cave/RandMapMgr.h"
#include "VsOtakaraName.h"
#include "CollInfo.h"
#include "JSystem/J3D/J3DModel.h"
#include "p2_host.h"
#include "p2_vs_paths.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace {

const int kWinRounds       = 2;
const int kMatchTicks      = 5 * 60 * 30;
const int kNextRoundTicks  = 3 * 30;
const int kMinCarriers     = 1; // a team with few Pikmin left can still pull
const int kMaxCarriers     = 100;
const f32 kDrawScale       = 2.5f;
const f32 kFullLead        = 25.0f; // a lead of this much carry power pulls at full speed
const f32 kMiddle          = 0.1f;  // |tug| below this is "in the middle"
const int kNarrowTicks     = 60 * 30; // sudden death: the middle shrinks to nothing, then it is a draw

struct Match {
	int ticksLeft;
	int overTicks; // sudden death so far
	int nextRound; // ticks until the marble comes back
	int side;      // the team pulling: 0 Red, 1 Blue, -1 nobody yet
	f32 power[2];
	f32 tug;
	Vector3f start;
	bool active;
};
Match sMatch;

int match_ticks()
{
	// For tests: MPPM_HEAVE_TICKS=<ticks> shortens the clock. Online every player needs the same value.
	static const char* const sEnv = getenv("MPPM_HEAVE_TICKS");
	const int ticks               = sEnv != nullptr ? atoi(sEnv) : 0;
	return ticks > 0 ? ticks : kMatchTicks;
}

Game::Pellet* marble_of(Game::VsGameSection* section)
{
	Game::Pellet* marble = section->mMarbleYellow[0];
	return marble != nullptr && marble->isAlive() ? marble : nullptr;
}

void place_marble(Game::VsGameSection* section, bool grow)
{
	Game::PelletList::cKind kind;
	char* name                 = const_cast<char*>(VsOtakaraName::cBedamaYellow);
	Game::PelletConfig* config = Game::PelletList::Mgr::getConfigAndKind(name, kind);
	Game::PelletInitArg arg;
	arg.mPelletIndex    = config->mParams.mIndex;
	arg.mTextIdentifier = config->mParams.mName.mData;
	arg.mPelletType     = kind;
	arg.mMinCarriers    = kMinCarriers;
	arg.mMaxCarriers    = kMaxCarriers;
	arg.mState          = grow ? Game::PelBirthType_ScaleAppear : Game::PelBirthType_Normal;
	Game::Pellet* marble = Game::pelletMgr->birth(&arg);
	if (marble == nullptr) return;
	Vector3f pos = sMatch.start; // on the ground: a pellet's position is its centre
	pos.y += 0.5f * marble->getCylinderHeight();
	marble->setPosition(pos, false);
	section->mMarbleYellow[0] = marble;
	sMatch.side               = -1;
}

void weigh(Game::Pellet* marble)
{
	sMatch.power[0] = sMatch.power[1] = 0.0f;
	{
		Game::Stickers stickers(marble);
		Iterator<Game::Creature> it(&stickers);
		CI_LOOP(it)
		{
			Game::Creature* creature = *it;
			if (!creature->isPiki()) continue;
			Game::Piki* piki = static_cast<Game::Piki*>(creature);
			const int team   = p2_color_team(piki->getKind());
			if (team >= 0) sMatch.power[team] += piki->getPelletCarryPower();
		}
	}
	// A tie holds the marble where it is; the side that was pulling keeps facing home.
	if (sMatch.power[0] > sMatch.power[1]) sMatch.side = 0;
	else if (sMatch.power[1] > sMatch.power[0]) sMatch.side = 1;
	else if (sMatch.power[0] <= 0.0f) sMatch.side = -1;
}

void finish(Game::VsGameSection* section, Game::VsGame::GameState* state, int winner, const char* why)
{
	printf("mppm: heave: %s wins (%s), rounds %d-%d, tug %.3f\n", winner == 0 ? "red" : "blue", why, section->mMarbleCount[0],
	       section->mMarbleCount[1], sMatch.tug);
	fflush(stdout);
	state->onBattleFinished(section, winner, false);
}

} // namespace

int p2_vs_heave(void)
{
	return Game::gameSystem != nullptr && Game::gameSystem->isVersusMode() && p2_net_vs_rules() == P2_VS_RULES_HEAVE;
}

void p2_vs_no_marbles(short& itemCode)
{
	if (Game::gameSystem != nullptr && Game::gameSystem->isVersusMode() && p2_net_vs_rules() != P2_VS_RULES_STOCK) itemCode = 0;
}

int p2_vs_cups(void) { return p2_vs_bounty() ? 0 : p2_vs_win_marbles(); }

int p2_vs_win_marbles(void) { return p2_vs_heave() ? kWinRounds : VS_WIN_YELLOW_MARBLE_NUM; }

void p2_vs_heave_reset(void)
{
	const Vector3f start = sMatch.start; // set by p2_vs_heave_setup, which can run before or after this
	const bool active    = sMatch.active;
	sMatch               = Match();
	sMatch.start         = start;
	sMatch.active        = active;
	sMatch.side          = -1;
	sMatch.ticksLeft     = match_ticks();
}

int p2_vs_heave_setup(Game::VsGameSection* section)
{
	sMatch.active = false;
	if (!p2_vs_heave()) return 0;
	p2_vs_heave_reset();
	Vector3f middle(0.0f);
	const bool measured = p2_vs_paths_measure() && p2_vs_paths_at(0.5f, middle);
	if (!measured) Game::Cave::randMapMgr->getItemDropPosition(middle, 0.5f, 0.5f);
	middle.y      = Game::mapMgr->getMinY(middle);
	sMatch.start  = middle;
	sMatch.active = true;
	for (int i = 0; i < 2; i++) { // calcVsScores leaves this alone when there are no home marbles
		section->mRedBlueScore[i] = 0.0f;
	}
	place_marble(section, false);
	printf("mppm: heave: marble at %.0f,%.0f,%.0f, onions %.0f apart (%s)\n", middle.x, middle.y, middle.z, measured ? p2_vs_paths_total() : 0.0f,
	       measured ? "measured" : "no paths");
	fflush(stdout);
	return 1;
}

void p2_vs_heave_tick(Game::VsGameSection* section, Game::VsGame::GameState* state)
{
	if (!p2_vs_heave() || !sMatch.active) return;
	if (state->mSubState != 0 || !Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive) || Game::gameSystem->paused()
	    || Game::gameSystem->paused_soft() || Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive || state->getLoseCauses(0)
	    || state->getLoseCauses(1)) {
		return;
	}

	Game::Pellet* marble = marble_of(section);
	if (marble != nullptr) {
		weigh(marble);
		sMatch.tug       = p2_vs_paths_tug(marble->getPosition());
		sMatch.nextRound = 0;
	} else {
		sMatch.power[0] = sMatch.power[1] = 0.0f;
		sMatch.tug                        = 0.0f;
		sMatch.side                       = -1;
		if (++sMatch.nextRound >= kNextRoundTicks) {
			sMatch.nextRound = 0;
			place_marble(section, true);
			printf("mppm: heave: next round, %d-%d\n", section->mMarbleCount[0], section->mMarbleCount[1]);
			fflush(stdout);
		}
	}

	if (sMatch.ticksLeft > 0) {
		sMatch.ticksLeft--;
		return;
	}
	// Time is up. A marble going into an Onion still counts for its round.
	if (marble != nullptr && marble->getStateID() == Game::PELSTATE_Goal) return;
	const int red  = section->mMarbleCount[0];
	const int blue = section->mMarbleCount[1];
	if (red != blue) {
		finish(section, state, red > blue ? 0 : 1, "rounds");
		return;
	}
	if (marble == nullptr) return;
	f32 middle = kMiddle * (1.0f - (f32)sMatch.overTicks / (f32)kNarrowTicks);
	if (middle < 0.001f) middle = 0.001f;
	if (fabsf(sMatch.tug) >= middle) {
		finish(section, state, sMatch.tug > 0.0f ? 0 : 1, sMatch.overTicks > 0 ? "sudden death" : "distance");
		return;
	}
	if (++sMatch.overTicks > kNarrowTicks) { // nobody has moved it off the middle: a draw
		printf("mppm: heave: draw, rounds %d-%d\n", red, blue);
		fflush(stdout);
		state->setLoseCause(0, Game::VsGame::VSLOSE_Finished);
		state->setLoseCause(1, Game::VsGame::VSLOSE_Finished);
	}
}

int p2_vs_heave_marble(Game::Pellet* pellet) { return pellet->mPelletFlag == Game::Pellet::FLAG_VS_BEDAMA_YELLOW && p2_vs_heave(); }

int p2_vs_heave_holding(Game::Piki* piki)
{
	Game::Creature* held = piki->isStickTo() ? piki->mSticker : nullptr;
	return held != nullptr && held->isPellet() && p2_vs_heave_marble(static_cast<Game::Pellet*>(held));
}

Game::Onyon* p2_vs_heave_goal(Game::Pellet* pellet)
{
	int side = sMatch.side;
	if (side < 0) side = pellet->getPikmins(Game::Blue) > pellet->getPikmins(Game::Red) ? 1 : 0;
	return p2_vs_team_onyon(side);
}

int p2_vs_heave_turned(Game::Pellet* pellet, Game::Onyon* goal)
{
	return p2_vs_heave_marble(pellet) && goal != nullptr && sMatch.side >= 0 && p2_vs_team_onyon(sMatch.side) != goal;
}

float p2_vs_heave_speed(float slowest, float fastest)
{
	f32 lead = fabsf(sMatch.power[0] - sMatch.power[1]);
	if (lead <= 0.0f) return 0.0f;
	if (lead > kFullLead) lead = kFullLead;
	return slowest + (fastest - slowest) * (lead / kFullLead);
}

float p2_vs_heave_radius(Game::Pellet* pellet)
{
	// The marble's edge as drawn, plus the room a Pikmin takes: they have to reach their places.
	const f32 edge = pellet->mCollTree->mPart->mBaseRadius > pellet->mConfig->mParams.mPRadius.mData ? pellet->mCollTree->mPart->mBaseRadius
	                                                                                                : pellet->mConfig->mParams.mPRadius.mData;
	return edge * kDrawScale + 6.0f;
}

void p2_vs_heave_slot(Game::Pellet* pellet, int slot, float* radius, float* angle)
{
	// Rings from the drawn edge outwards, each with a place every 9 units.
	f32 ring  = p2_vs_heave_radius(pellet);
	int first = 0;
	for (;;) {
		const int places = (int)(TAU * ring / 9.0f);
		if (slot < first + places) {
			*radius = ring;
			*angle  = TAU * (f32)(slot - first) / (f32)places + pellet->mAngleOffset;
			return;
		}
		first += places;
		ring += 9.0f;
	}
}

void p2_vs_heave_draw(Game::Pellet* pellet)
{
	if (!p2_vs_heave_marble(pellet)) return;
	J3DModel* model = pellet->mModel->mJ3dModel;
	model->mModelScale.x *= kDrawScale;
	model->mModelScale.y *= kDrawScale;
	model->mModelScale.z *= kDrawScale;
	model->mPosMtx[1][3] += (kDrawScale - 1.0f) * 0.5f * pellet->getCylinderHeight() * pellet->mScale.y;
	pellet->mCollTree->mPart->setScale(kDrawScale);
}

unsigned p2_vs_heave_hash(unsigned hash)
{
	if (!p2_vs_heave()) return hash;
	union {
		f32 f;
		unsigned u;
	} words[3];
	words[0].f             = sMatch.tug;
	words[1].f             = sMatch.power[0];
	words[2].f             = sMatch.power[1];
	const unsigned state[] = { (unsigned)sMatch.ticksLeft, (unsigned)sMatch.overTicks, (unsigned)sMatch.nextRound, (unsigned)sMatch.side,
		                       words[0].u, words[1].u, words[2].u };
	for (unsigned i = 0; i < sizeof(state) / sizeof(state[0]); i++) {
		hash = (hash ^ state[i]) * 16777619u;
	}
	return hash;
}

extern "C" int p2_vs_heave_hud(P2HeaveHud* out)
{
	if (!p2_vs_heave() || !sMatch.active) return 0;
	Game::VsGameSection* section = static_cast<Game::VsGameSection*>(Game::gameSystem->getSection());
	if (section == nullptr || section->mCurrentState == nullptr || section->mCurrentState->mId != Game::VsGame::VGS_Game
	    || !Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive) || Game::moviePlayer->mDemoState != Game::DEMOSTATE_Inactive) {
		return 0;
	}
	out->seconds     = (sMatch.ticksLeft + 29) / 30;
	out->suddenDeath = sMatch.ticksLeft <= 0;
	for (int i = 0; i < 2; i++) {
		out->rounds[i] = section->mMarbleCount[i];
		out->power[i]  = (int)(sMatch.power[i] + 0.5f);
	}
	out->tug     = sMatch.tug;
	out->waiting = section->mMarbleYellow[0] == nullptr;
	return 1;
}
