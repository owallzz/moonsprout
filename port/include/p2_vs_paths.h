/* Where things are between the two Onions of a 2-Player Battle, along the paths Pikmin carry things, for the
 * modes with their own rules (vs_heave.cpp, vs_bounty.cpp). Part of the simulation. port/game/vs_paths.cpp. */
#ifndef P2_VS_PATHS_H
#define P2_VS_PATHS_H

#include "Vector3.h"

namespace Game {
struct Onyon;
}

Game::Onyon* p2_vs_team_onyon(int team); /* 0 Red, 1 Blue */
/* Measures the arena in play; the calls below use the result. False = no way between the Onions. */
bool p2_vs_paths_measure(void);
float p2_vs_paths_total(void); /* length of the shortest way between the Onions */
/* The point on that way at this share of it: 0 = the Red Onion, 1 = the Blue one. */
bool p2_vs_paths_at(float share, Vector3f& out);
/* How much nearer pos is to the Red Onion: 1 = at the Red Onion, 0 = halfway, -1 = at the Blue one. */
float p2_vs_paths_tug(const Vector3f& pos);
/* A random waypoint whose tug is within `spread` of `tug`, anywhere on the map; else a point on the way. */
bool p2_vs_paths_spot(float tug, float spread, Vector3f& out);

#endif /* P2_VS_PATHS_H */
