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
#include "Game/cellPyramid.h"
#include "Game/pelletMgr.h"
#include "Game/Cave/RandMapMgr.h"
#include "Game/routeMgr.h"
#include "VsOtakaraName.h"
#include "CollInfo.h"
#include "JSystem/J3D/J3DModel.h"
#include "p2_host.h"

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
const int kMaxWaypoints    = 512;
const f32 kFar             = 1.0e9f;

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

// Path length from each team's Onion to every waypoint, for the arena in play.
struct Paths {
	int count;
	f32 dist[2][kMaxWaypoints];
	s16 next[kMaxWaypoints]; // the next waypoint towards the Red Onion
	f32 total;               // Red Onion to Blue Onion
};
Paths sPaths;

int match_ticks()
{
	// For tests: MPPM_HEAVE_TICKS=<ticks> shortens the clock. Online every player needs the same value.
	static const char* const sEnv = getenv("MPPM_HEAVE_TICKS");
	const int ticks               = sEnv != nullptr ? atoi(sEnv) : 0;
	return ticks > 0 ? ticks : kMatchTicks;
}

Game::Onyon* team_onyon(int team) { return Game::ItemOnyon::mgr->getOnyon(team == 0 ? ONYON_TYPE_RED : ONYON_TYPE_BLUE); }

f32 flat_distance(const Vector3f& a, const Vector3f& b)
{
	const f32 x = a.x - b.x;
	const f32 z = a.z - b.z;
	return sqrtf(x * x + z * z);
}

// Dijkstra over the arena's waypoints. A link counts both ways: the marble is pulled along it in both.
void measure_from(int team, Game::RouteMgr* routes)
{
	static bool done[kMaxWaypoints];
	f32* dist = sPaths.dist[team];
	for (int i = 0; i < sPaths.count; i++) {
		dist[i] = kFar;
		done[i] = false;
	}
	Game::WayPoint* home = team_onyon(team)->mGoalWayPoint;
	dist[home->mIndex]   = flat_distance(home->mPosition, team_onyon(team)->getPosition());
	if (team == 0) sPaths.next[home->mIndex] = -1;
	for (;;) {
		int at = -1;
		for (int i = 0; i < sPaths.count; i++) {
			if (!done[i] && dist[i] < kFar && (at < 0 || dist[i] < dist[at])) at = i;
		}
		if (at < 0) return;
		done[at]           = true;
		Game::WayPoint* wp = routes->getWayPoint((s16)at);
		for (int i = 0; i < 16; i++) {
			const int to = i < 8 ? wp->mToLinks[i] : wp->mFromLinks[i - 8];
			if (to < 0 || to >= sPaths.count || done[to]) continue;
			const f32 d = dist[at] + flat_distance(wp->mPosition, routes->getWayPoint((s16)to)->mPosition);
			if (d < dist[to]) {
				dist[to] = d;
				if (team == 0) sPaths.next[to] = (s16)at;
			}
		}
	}
}

// Fills sPaths and returns the point halfway along the shortest way between the Onions.
bool measure_arena(Vector3f& middle)
{
	sPaths.count            = 0;
	Game::RouteMgr* routes  = Game::mapMgr != nullptr ? Game::mapMgr->mRouteMgr : nullptr;
	Game::Onyon* onyons[2]  = { team_onyon(0), team_onyon(1) };
	if (routes == nullptr || routes->mCount > kMaxWaypoints || onyons[0] == nullptr || onyons[1] == nullptr
	    || onyons[0]->mGoalWayPoint == nullptr || onyons[1]->mGoalWayPoint == nullptr) {
		return false;
	}
	sPaths.count = routes->mCount;
	measure_from(0, routes);
	measure_from(1, routes);
	const f32* dist = sPaths.dist[0];
	int at          = onyons[1]->mGoalWayPoint->mIndex;
	if (dist[at] >= kFar) { // no way between the Onions
		sPaths.count = 0;
		return false;
	}
	const f32 lastLeg = flat_distance(onyons[1]->mGoalWayPoint->mPosition, onyons[1]->getPosition());
	sPaths.total      = dist[at] + lastLeg;
	const f32 half    = 0.5f * sPaths.total;
	while (sPaths.next[at] >= 0 && dist[sPaths.next[at]] > half) {
		at = sPaths.next[at];
	}
	const Vector3f a = routes->getWayPoint((s16)at)->mPosition;
	middle           = a;
	if (sPaths.next[at] >= 0 && dist[at] > half) {
		const Vector3f b = routes->getWayPoint(sPaths.next[at])->mPosition;
		const f32 leg    = dist[at] - dist[sPaths.next[at]];
		const f32 part   = leg > 0.0f ? (dist[at] - half) / leg : 0.0f;
		middle           = Vector3f(a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part, a.z + (b.z - a.z) * part);
	}
	return true;
}

// Where the marble is between the Onions, along the paths Pikmin carry it.
f32 measure_tug(Game::Pellet* marble)
{
	const Vector3f pos = marble->getPosition();
	f32 way[2]         = { flat_distance(pos, team_onyon(0)->getPosition()), flat_distance(pos, team_onyon(1)->getPosition()) };
	f32 total          = way[0] + way[1];
	Vector3f from      = pos;
	Game::WPEdgeSearchArg search(from);
	Sys::Sphere sphere;
	sphere.mPosition = pos;
	sphere.mRadius   = 1.0f;
	search.mRoomID   = static_cast<Game::RoomMapMgr*>(Game::mapMgr)->findRoomIndex(sphere);
	if (sPaths.count > 0 && Game::mapMgr->mRouteMgr->getNearestEdge(search)) {
		const Vector3f a = search.mWp1->mPosition;
		const Vector3f b = search.mWp2->mPosition;
		const f32 x      = b.x - a.x;
		const f32 z      = b.z - a.z;
		const f32 length = sqrtf(x * x + z * z);
		f32 part         = length > 0.0f ? ((pos.x - a.x) * x + (pos.z - a.z) * z) / (length * length) : 0.0f;
		part             = part < 0.0f ? 0.0f : (part > 1.0f ? 1.0f : part);
		for (int team = 0; team < 2; team++) {
			const f32 viaA = sPaths.dist[team][search.mWp1->mIndex] + part * length;
			const f32 viaB = sPaths.dist[team][search.mWp2->mIndex] + (1.0f - part) * length;
			way[team]      = viaA < viaB ? viaA : viaB;
		}
		total = sPaths.total;
	}
	if (total <= 0.0f) return 0.0f;
	const f32 tug = (way[1] - way[0]) / total;
	return tug > 1.0f ? 1.0f : (tug < -1.0f ? -1.0f : tug);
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
	const bool measured = measure_arena(middle);
	if (!measured) Game::Cave::randMapMgr->getItemDropPosition(middle, 0.5f, 0.5f);
	middle.y      = Game::mapMgr->getMinY(middle);
	sMatch.start  = middle;
	sMatch.active = true;
	for (int i = 0; i < 2; i++) { // calcVsScores leaves this alone when there are no home marbles
		section->mRedBlueScore[i] = 0.0f;
	}
	place_marble(section, false);
	printf("mppm: heave: marble at %.0f,%.0f,%.0f, onions %.0f apart (%s)\n", middle.x, middle.y, middle.z, measured ? sPaths.total : 0.0f,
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
		sMatch.tug       = measure_tug(marble);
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
	return team_onyon(side);
}

int p2_vs_heave_turned(Game::Pellet* pellet, Game::Onyon* goal)
{
	return p2_vs_heave_marble(pellet) && goal != nullptr && sMatch.side >= 0 && team_onyon(sMatch.side) != goal;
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
