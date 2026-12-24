// Path lengths between the Onions of a 2-Player Battle (port/include/p2_vs_paths.h). Host-only file, built
// into the game library. Part of the simulation: no allocation, and the only random numbers are the game's.
#include "Game/Entities/ItemOnyon.h"
#include "Game/MapMgr.h"
#include "Game/cellPyramid.h"
#include "Game/Cave/RandMapMgr.h"
#include "Game/routeMgr.h"
#include "Dolphin/rand.h"
#include "p2_vs_paths.h"

#include <math.h>

namespace {

const int kMaxWaypoints = 512;
const f32 kFar          = 1.0e9f;

// Path length from each team's Onion to every waypoint, for the arena in play.
struct Paths {
	int count;
	f32 dist[2][kMaxWaypoints];
	s16 next[kMaxWaypoints]; // the next waypoint towards the Red Onion
	f32 total;               // Red Onion to Blue Onion
};
Paths sPaths;

f32 flat_distance(const Vector3f& a, const Vector3f& b)
{
	const f32 x = a.x - b.x;
	const f32 z = a.z - b.z;
	return sqrtf(x * x + z * z);
}

Vector3f between(const Vector3f& a, const Vector3f& b, f32 part)
{
	return Vector3f(a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part, a.z + (b.z - a.z) * part);
}

// Dijkstra over the arena's waypoints. A link counts both ways: things are carried along it in both.
void measure_from(int team, Game::RouteMgr* routes)
{
	static bool done[kMaxWaypoints];
	f32* dist = sPaths.dist[team];
	for (int i = 0; i < sPaths.count; i++) {
		dist[i] = kFar;
		done[i] = false;
	}
	Game::WayPoint* home = p2_vs_team_onyon(team)->mGoalWayPoint;
	dist[home->mIndex]   = flat_distance(home->mPosition, p2_vs_team_onyon(team)->getPosition());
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

} // namespace

Game::Onyon* p2_vs_team_onyon(int team) { return Game::ItemOnyon::mgr->getOnyon(team == 0 ? ONYON_TYPE_RED : ONYON_TYPE_BLUE); }

bool p2_vs_paths_measure(void)
{
	sPaths.count            = 0;
	sPaths.total            = 0.0f;
	Game::RouteMgr* routes  = Game::mapMgr != nullptr ? Game::mapMgr->mRouteMgr : nullptr;
	Game::Onyon* onyons[2]  = { p2_vs_team_onyon(0), p2_vs_team_onyon(1) };
	if (routes == nullptr || routes->mCount > kMaxWaypoints || onyons[0] == nullptr || onyons[1] == nullptr
	    || onyons[0]->mGoalWayPoint == nullptr || onyons[1]->mGoalWayPoint == nullptr) {
		return false;
	}
	sPaths.count = routes->mCount;
	measure_from(0, routes);
	measure_from(1, routes);
	const int blue = onyons[1]->mGoalWayPoint->mIndex;
	if (sPaths.dist[0][blue] >= kFar) { // no way between the Onions
		sPaths.count = 0;
		return false;
	}
	sPaths.total = sPaths.dist[0][blue] + flat_distance(onyons[1]->mGoalWayPoint->mPosition, onyons[1]->getPosition());
	return true;
}

float p2_vs_paths_total(void) { return sPaths.total; }

bool p2_vs_paths_at(float share, Vector3f& out)
{
	if (sPaths.count <= 0) return false;
	Game::RouteMgr* routes = Game::mapMgr->mRouteMgr;
	const f32* dist        = sPaths.dist[0];
	const f32 want         = share * sPaths.total;
	int at                 = p2_vs_team_onyon(1)->mGoalWayPoint->mIndex;
	// `from` is the end of the leg nearer to Blue, `to` the one nearer to Red.
	Vector3f from = p2_vs_team_onyon(1)->getPosition();
	f32 fromDist  = sPaths.total;
	while (dist[at] > want && sPaths.next[at] >= 0) {
		from     = routes->getWayPoint((s16)at)->mPosition;
		fromDist = dist[at];
		at       = sPaths.next[at];
	}
	Vector3f to = routes->getWayPoint((s16)at)->mPosition;
	f32 toDist  = dist[at];
	if (toDist > want) {
		from     = to;
		fromDist = toDist;
		to       = p2_vs_team_onyon(0)->getPosition();
		toDist   = 0.0f;
	}
	out = between(from, to, fromDist > toDist ? (fromDist - want) / (fromDist - toDist) : 0.0f);
	return true;
}

float p2_vs_paths_tug(const Vector3f& pos)
{
	f32 way[2]    = { flat_distance(pos, p2_vs_team_onyon(0)->getPosition()), flat_distance(pos, p2_vs_team_onyon(1)->getPosition()) };
	f32 total     = way[0] + way[1];
	Vector3f from = pos;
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

bool p2_vs_paths_spot(float tug, float spread, Vector3f& out)
{
	if (sPaths.count <= 0) return false;
	s16 found[kMaxWaypoints];
	int count = 0;
	for (int i = 0; i < sPaths.count; i++) {
		if (sPaths.dist[0][i] >= kFar || sPaths.dist[1][i] >= kFar) continue;
		const f32 at = (sPaths.dist[1][i] - sPaths.dist[0][i]) / sPaths.total;
		if (fabsf(at - tug) <= spread) found[count++] = (s16)i;
	}
	if (count == 0) return p2_vs_paths_at(0.5f * (1.0f - tug), out);
	int pick = (int)(randFloat() * (f32)count);
	if (pick >= count) pick = count - 1;
	out = Game::mapMgr->mRouteMgr->getWayPoint(found[pick])->mPosition;
	return true;
}
