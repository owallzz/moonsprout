// 2-Player Battle fight test. Host-only file, built into the game library (not in the matching build).
//
// MPPM_VS_FIGHT_TEST=1 with --vs-stage: two seconds into the first match, every red and blue Pikmin on
// the field is set free next to one of the other team, away from the captains' whistles. The log then
// says how long each fight lasted and how it ended:
//
//   mppm: fight: 25 pairs
//   mppm: fight: t=120 red=25 blue=25 fighting=50
//   mppm: fight: over ticks=212 killed=1
//
// MPPM_VS_END_TEST=<ticks> ends every match after that many ticks: the red side wins, as if it had
// brought the blue marble home. A 2-player Challenge course runs out of time instead. For testing what
// comes after a match.
//
// MPPM_HEAVE_TEST=<round>;<round>;... in a Heave match sends Pikmin to the marble two seconds into each
// round. A round is <red>:<blue>, or <red>:<blue>+<red>:<blue> where the second part comes five seconds
// later. The last one repeats.
//
// MPPM_BOUNTY_TEST=<team><team>... in a Bounty Swap match: every ten seconds the next team (R or B, r or b
// for the biggest it can reach, - for nobody; the last one repeats) beats the wild enemies on its side, and its
// Pikmin and captain are put at the first to carry it.
//
// tools/net/vs_match_test.py uses these. They change the match, so its checksums match no other run,
// and online every player needs the same values.
#include "Game/Entities/ItemOnyon.h"
#include "Game/GameSystem.h"
#include "Game/MapMgr.h"
#include "Game/Navi.h"
#include "Game/Piki.h"
#include "Game/PikiMgr.h"
#include "Game/EnemyBase.h"
#include "Game/VsGame.h"
#include "Game/VsGameSection.h"
#include "Game/pelletMgr.h"
#include "PikiAI.h"
#include "p2_host.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

const int kStartTicks = 60;
const int kMaxPairs   = 50;

// The Pikmin of each side, and for each red one the fight it is in: they change opponents as they go.
struct Pair {
	Game::Piki* piki[2];
	Game::Piki* rival;
	int since;
};

Pair sPairs[kMaxPairs];
int sPairCount = 0;
int sTicks     = 0;
bool sPlaced   = false;

void place()
{
	Game::Piki* team[2][kMaxPairs];
	int count[2] = { 0, 0 };
	Iterator<Game::Piki> it(Game::pikiMgr);
	CI_LOOP(it)
	{
		Game::Piki* piki = *it;
		const int kind   = piki->getKind();
		const int side   = kind == Game::Red ? 0 : (kind == Game::Blue ? 1 : -1);
		if (side >= 0 && piki->isAlive() && count[side] < kMaxPairs) team[side][count[side]++] = piki;
	}
	sPairCount = count[0] < count[1] ? count[0] : count[1];

	const Vector3f home = Game::naviMgr->getAt(0)->getPosition();
	for (int i = 0; i < sPairCount; i++) {
		// A ring around the red captain, wide enough that one pair does not reach the next.
		const f32 angle = 6.2831853f * (f32)i / (f32)sPairCount;
		for (int side = 0; side < 2; side++) {
			const f32 radius = 100.0f + 15.0f * (f32)side;
			Vector3f pos(home.x + radius * sinf(angle), home.y, home.z + radius * cosf(angle));
			pos.y            = Game::mapMgr->getMinY(pos);
			Game::Piki* piki = team[side][i];
			piki->mBrain->start(PikiAI::ACT_Free, nullptr);
			piki->setPosition(pos, false);
			sPairs[i].piki[side] = piki;
		}
		sPairs[i].rival = nullptr;
	}
	printf("mppm: fight: %d pairs\n", sPairCount);
}

} // namespace

static void end_test_tick()
{
	static const char* const sEnv = getenv("MPPM_VS_END_TEST");
	static const int sAfter       = sEnv != nullptr ? atoi(sEnv) : 0;
	static int sPlayed            = 0;
	if (sAfter <= 0 || !p2_net_session_active() || Game::gameSystem == nullptr || !Game::gameSystem->isMultiplayerMode()) return;
	if (!Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive)) {
		sPlayed = 0;
		return;
	}
	if (++sPlayed != sAfter) return;
	Game::VsGameSection* section = (Game::VsGameSection*)Game::gameSystem->getSection();
	const bool battle            = Game::gameSystem->isVersusMode();
	if (battle) {
		section->mCurrentState->onBattleFinished(section, 0, false);
	} else {
		section->mTimeLimit = 0.01f;
	}
	printf("mppm: fight: match on stage %d ended by MPPM_VS_END_TEST\n", battle ? section->mVsStageNum : section->mChallengeStageNum);
	fflush(stdout);
}

// Sends Pikmin that are not on the marble yet; those of a team are taken in list order.
// `away`: how far from it the Pikmin start; the captains a little further.
static void heave_send(Game::Pellet* marble, const int* wanted, f32 away, const char* what)
{
	int sent[2] = { 0, 0 };
	Iterator<Game::Piki> it(Game::pikiMgr);
	CI_LOOP(it)
	{
		Game::Piki* piki = *it;
		const int team   = p2_color_team(piki->getKind());
		if (team < 0 || !piki->isAlive() || sent[team] >= wanted[team] || piki->getCurrActionID() == PikiAI::ACT_Transport) continue;
		PikiAI::ActTransportArg arg;
		arg.mPellet = marble;
		arg.mGoal   = nullptr;
		Vector3f pos = marble->getPosition();
		// Each team in a half circle on the side of its own Onion.
		const Vector3f home = Game::ItemOnyon::mgr->getOnyon(team == 0 ? ONYON_TYPE_RED : ONYON_TYPE_BLUE)->getPosition();
		const f32 angle     = atan2f(home.x - pos.x, home.z - pos.z) + 0.15f * (f32)(sent[team] % 15 - 7);
		pos.x += away * sinf(angle);
		pos.z += away * cosf(angle);
		pos.y = Game::mapMgr->getMinY(pos);
		piki->setPosition(pos, false);
		piki->mBrain->start(PikiAI::ACT_Transport, &arg);
		sent[team]++;
	}
	for (int i = 0; i < p2_navi_count(); i++) { // the captains come along, to watch
		Game::Navi* navi = Game::naviMgr->getAt(i);
		if (navi == nullptr || !navi->isAlive() || wanted[p2_navi_team(i)] == 0) continue;
		Vector3f pos        = marble->getPosition();
		const Vector3f home = Game::ItemOnyon::mgr->getOnyon(p2_navi_team(i) == 0 ? ONYON_TYPE_RED : ONYON_TYPE_BLUE)->getPosition();
		const f32 angle     = atan2f(home.x - pos.x, home.z - pos.z) + 0.3f * (f32)i;
		pos.x += 1.6f * away * sinf(angle);
		pos.z += 1.6f * away * cosf(angle);
		pos.y = Game::mapMgr->getMinY(pos);
		navi->setPosition(pos, false);
	}
	printf("mppm: %s test: sent %d red, %d blue\n", what, sent[0], sent[1]);
	fflush(stdout);
}

static void heave_test_tick()
{
	static const char* const sEnv = getenv("MPPM_HEAVE_TEST");
	static const char* sAt        = sEnv;
	static int sRoundTicks        = 0;
	if (sEnv == nullptr || !p2_vs_heave() || !Game::gameSystem->isFlag(Game::GAMESYS_IsPlaying) || Game::gameSystem->paused()) return;
	Game::VsGameSection* section = (Game::VsGameSection*)Game::gameSystem->getSection();
	Game::Pellet* marble         = section->mMarbleYellow[0];
	if (marble == nullptr || !marble->isAlive()) {
		if (sRoundTicks > 0) {
			const char* next = strchr(sAt, ';');
			if (next != nullptr) sAt = next + 1;
		}
		sRoundTicks = 0;
		return;
	}
	sRoundTicks++;
	int n[4]        = { 0, 0, 0, 0 };
	const int parts = sscanf(sAt, "%d:%d+%d:%d", &n[0], &n[1], &n[2], &n[3]);
	if (sRoundTicks == 60 && parts >= 2) heave_send(marble, n, 100.0f, "heave");
	if (sRoundTicks == 210 && parts == 4) heave_send(marble, n + 2, 100.0f, "heave");
	if (sRoundTicks % 150 == 0) {
		P2HeaveHud hud;
		if (p2_vs_heave_hud(&hud)) {
			const Vector3f pos = marble->getPosition();
			printf("mppm: heave test: t=%d red=%d blue=%d tug=%.3f pos=%.0f,%.0f left=%d rounds=%d-%d\n", sRoundTicks, hud.power[0],
			       hud.power[1], hud.tug, pos.x, pos.z, hud.seconds, hud.rounds[0], hud.rounds[1]);
			fflush(stdout);
		}
	}
}

static void bounty_test_tick()
{
	static const char* const sEnv = getenv("MPPM_BOUNTY_TEST");
	static const char* sAt        = sEnv;
	static int sMatchTicks        = 0;
	static Game::EnemyBase* sBeaten = nullptr;
	static int sTeam              = 0;
	P2BountyHud hud;
	if (sEnv == nullptr || sEnv[0] == 0 || !p2_vs_bounty()) return;
	if (!p2_vs_bounty_hud(&hud)) {
		sMatchTicks = 0;
		sBeaten     = nullptr;
		sAt         = sEnv;
		return;
	}
	if (Game::gameSystem->paused()) return;
	sMatchTicks++;
	if (sMatchTicks % 300 == 30) { // the captain first: an enemy nobody is near sleeps through everything
		sTeam   = *sAt == 'R' || *sAt == 'r' ? 0 : (*sAt == 'B' || *sAt == 'b' ? 1 : -1);
		sBeaten = sTeam >= 0 ? p2_vs_bounty_wild(sTeam, *sAt >= 'a') : nullptr;
		if (sAt[1] != 0) sAt++;
		if (sBeaten != nullptr) {
			Vector3f pos    = sBeaten->getPosition();
			Game::Navi* navi = Game::naviMgr->getAt(sTeam);
			pos.x += 25.0f;
			pos.y = Game::mapMgr->getMinY(pos);
			if (navi != nullptr && navi->isAlive()) navi->setPosition(pos, false);
		}
	}
	if (sMatchTicks % 300 == 60 && sBeaten != nullptr) sBeaten->addDamage(sBeaten->mMaxHealth * 2.0f, 1.0f);
	if (sMatchTicks % 300 > 61 && sMatchTicks % 300 < 70 && sTeam >= 0) { // the others there too: nobody steers the carriers
		Game::EnemyBase* other = p2_vs_bounty_wild(sTeam, false);
		if (other != nullptr) other->addDamage(other->mMaxHealth * 2.0f, 1.0f);
	}
	if (sBeaten != nullptr && sBeaten->mPellet != nullptr) {
		const int wanted[2] = { sTeam == 0 ? 20 : 0, sTeam == 1 ? 20 : 0 };
		heave_send(sBeaten->mPellet, wanted, 25.0f, "bounty"); // near: enemies also die beside walls
		sBeaten = nullptr;
	}
	if (sMatchTicks % 150 == 0) {
		printf("mppm: bounty test: t=%d pikmin=%d-%d attackers=%d-%d incoming=%d left=%d\n", sMatchTicks, hud.pikmin[0], hud.pikmin[1],
		       hud.attackers[0], hud.attackers[1], hud.incoming, hud.seconds);
		fflush(stdout);
	}
}

void p2_net_fight_test_tick()
{
	end_test_tick();
	heave_test_tick();
	bounty_test_tick();
	static const bool sOn = getenv("MPPM_VS_FIGHT_TEST") != nullptr;
	if (!sOn || !p2_net_session_active() || Game::gameSystem == nullptr || !Game::gameSystem->isVersusMode() || Game::pikiMgr == nullptr
	    || Game::naviMgr == nullptr || Game::mapMgr == nullptr) {
		return;
	}
	if (!sPlaced) {
		if (!Game::gameSystem->isFlag(Game::GAMESYS_IsGameWorldActive) || Game::gameSystem->paused()) return;
		if (++sTicks < kStartTicks) return;
		sPlaced = true;
		sTicks  = 0;
		place();
	}
	sTicks++;

	int alive[2] = { 0, 0 };
	int fighting = 0;
	for (int i = 0; i < sPairCount; i++) {
		Pair& pair            = sPairs[i];
		Game::Piki* const red = pair.piki[0];
		Game::Piki* rival     = red != nullptr && red->isAlive() ? red->getVsBattlePiki() : nullptr;
		if (rival != pair.rival) {
			if (pair.rival != nullptr) {
				const bool killed = !red->isAlive() || !pair.rival->isAlive();
				printf("mppm: fight: over ticks=%d killed=%d\n", sTicks - pair.since, killed ? 1 : 0);
			}
			pair.rival = rival;
			pair.since = sTicks;
		}
		for (int side = 0; side < 2; side++) {
			Game::Piki* piki = pair.piki[side];
			if (piki == nullptr) continue;
			if (!piki->isAlive()) { // the object is reused for the next Pikmin: forget it
				pair.piki[side] = nullptr;
				continue;
			}
			alive[side]++;
			if (piki->getVsBattlePiki() != nullptr) fighting++;
		}
	}
	if (sTicks % 30 == 0) {
		printf("mppm: fight: t=%d red=%d blue=%d fighting=%d\n", sTicks, alive[0], alive[1], fighting);
		fflush(stdout);
	}
}
