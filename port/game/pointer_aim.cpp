// Mouse pointer aim, game side (port/include/p2_pointer_aim.h has the design). Built with the game
// (CMakeLists.txt: port/game/*) so it can read the captains and their cameras.
//
// Encode: once per pad read, before the netplay exchange, find the captain the mouse player
// controls, cast a ray from that captain's camera through the mouse, and pack where it meets the
// ground (as an offset from the captain) into the port's analogA / analogB. Local only: the result
// is ordinary pad state from here on. Gyro aim (port/include/p2_gyro_aim.h) does the same from a
// pointer it moves itself, one for each player.
//
// Decode: p2_pointer_aim_offset, called from Navi::makeVelocity on every peer.

#include "Camera.h"
#include "Graphics.h"
#include "System.h"
#include "Viewport.h"
#include "Dolphin/pad.h"
#include "Game/CameraMgr.h"
#include "Game/MapMgr.h"
#include "Game/Navi.h"
#include "Game/NaviParms.h"
#include "JSystem/JUtility/JUTGamePad.h"
#include "sysMath.h"
#include "trig.h"

#include "p2_gyro_aim.h"
#include "p2_host.h"
#include "p2_pointer_aim.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

extern "C" int p2_game_field_play(void); // port/game/pad_menu_layout.cpp
extern "C" int p2_game_in_field(void);   // the same file

namespace {

// How far above or below the captain the ground under the pointer may be (world units) before it
// counts as another level (a ledge seen from below, the floor under a bridge).
constexpr float kMaxStep = 150.0f;

// The captain whose controller reads `port`, or nullptr (no section, or that player has none).
Game::Navi* navi_for_port(int port)
{
	Game::NaviMgr* mgr = Game::naviMgr;
	if (mgr == nullptr) {
		return nullptr;
	}
	const int max = mgr->getMax();
	for (int i = 0; i < max; ++i) {
		Game::Navi* navi = mgr->getAt(i);
		if (navi != nullptr && navi->isAlive() && navi->mController1 != nullptr && navi->mController1->getPortNum() == port
		    && navi->mCamera != nullptr) {
			return navi;
		}
	}
	return nullptr;
}

// The part of the frame (as fractions, 0..1) the camera draws into: the bounds of a viewport on
// screen that shows it (2-Player Battle splits the frame in two). False when none does, e.g. a
// captain whose view is not presented, or while the views are being swapped.
bool camera_rect(Camera* camera, float& x0, float& y0, float& x1, float& y1)
{
	Graphics* gfx = sys != nullptr ? sys->getGfx() : nullptr;
	if (gfx == nullptr) {
		return false;
	}
	const float w = static_cast<float>(System::getRenderModeObj()->fbWidth);
	const float h = static_cast<float>(System::getRenderModeObj()->efbHeight);
	if (!(w > 0.0f && h > 0.0f)) {
		return false;
	}
	const int count = gfx->getViewportNum();
	for (int i = 0; i < count; ++i) {
		Viewport* vp = gfx->getViewport(i);
		if (vp == nullptr || vp->getCamera() != camera || !vp->viewable()) {
			continue;
		}
		Rectf& b = vp->mBounds2;
		x0       = b.p1.x / w;
		y0       = b.p1.y / h;
		x1       = b.p2.x / w;
		y1       = b.p2.y / h;
		return true;
	}
	return false;
}

// The ground point under (vx, vy), a fraction of the view of `navi`'s camera.
bool ground_under_view(Game::Navi* navi, float vx, float vy, Vector3f& out)
{
	Camera* camera = navi->mCamera;
	Matrixf* view  = camera->getViewMatrix(false);
	if (view == nullptr) {
		return false;
	}
	const float ndcX = vx * 2.0f - 1.0f;
	const float ndcY = 1.0f - vy * 2.0f;

	float eye[3], dir[3];
	p2pointer::picture_ray(view->mMatrix.mtxView, camera->mViewAngle, camera->mAspectRatio, ndcX, ndcY, eye, dir);

	// The plane at the captain's feet, then again at the ground height found there (twice), so the
	// cursor lands on slopes and steps too. A probe that misses the map (off its edge, over a pit:
	// getMinY gives FLOAT_DIST_MIN, or 0 in a cave) or lands on another level far above or below
	// keeps the last good plane, so the ray is never sent off to the horizon.
	const Vector3f naviPos = navi->getPosition();
	float groundY          = naviPos.y;
	float x = 0.0f, z = 0.0f;
	if (!p2pointer::ray_ground(eye, dir, groundY, x, z)) {
		return false;
	}
	for (int pass = 0; pass < 2 && Game::mapMgr != nullptr; ++pass) {
		Vector3f probe(x, groundY, z);
		const float y = Game::mapMgr->getMinY(probe);
		if (!(y > FLOAT_DIST_MIN * 0.5f) || std::fabs(y - naviPos.y) > kMaxStep) {
			break;
		}
		float nx = 0.0f, nz = 0.0f;
		if (!p2pointer::ray_ground(eye, dir, y, nx, nz)) {
			break;
		}
		groundY = y;
		x       = nx;
		z       = nz;
	}
	out = Vector3f(x, groundY, z);
	return true;
}

// The ground point under the mouse (fx, fy: fraction of the picture) as seen by `navi`'s camera.
bool ground_under_pointer(Game::Navi* navi, float fx, float fy, Vector3f& out)
{
	float x0, y0, x1, y1;
	if (!camera_rect(navi->mCamera, x0, y0, x1, y1) || !(x1 > x0 && y1 > y0)) {
		return false;
	}
	if (fx < x0 || fx >= x1 || fy < y0 || fy >= y1) {
		return false; // over the other player's half
	}
	return ground_under_view(navi, (fx - x0) / (x1 - x0), (fy - y0) / (y1 - y0), out);
}

// MPPM_POINTER_AIM_LOG=1: once a second for each port, the captain, the ground under the pointer
// and where the cursor (the whistle) ended up last tick, for headless checks.
void log_aim(const char* source, int port, float fx, float fy, Game::Navi* navi, const Vector3f& ground, p2pointer::Packed packed)
{
	static const bool sLog = std::getenv("MPPM_POINTER_AIM_LOG") != nullptr;
	static int sLogCount[PAD_MAX_CONTROLLERS] = {};
	if (sLog && (sLogCount[port]++ % 60) == 0) {
		const Vector3f naviPos = navi->getPosition();
		const Vector3f cursor  = navi->mWhistle != nullptr ? navi->mWhistle->mPosition : naviPos;
		std::fprintf(stderr, "[%s] port %d pick %.3f,%.3f navi %.1f,%.1f,%.1f ground %.1f,%.1f,%.1f cursor %.1f,%.1f,%.1f bytes %u,%u\n",
		             source, port, fx, fy, naviPos.x, naviPos.y, naviPos.z, ground.x, ground.y, ground.z, cursor.x, cursor.y, cursor.z,
		             packed.angle, packed.radius);
	}
}

// Gyro aim: each player's pointer on their view, and who aims when a player has a mouse too.
p2gyro::Pointer sGyroPointer[PAD_MAX_CONTROLLERS];
p2gyro::Owner sAimOwner[PAD_MAX_CONTROLLERS];

// Moves `port`'s gyro pointer and packs the cursor under it.
void aim_gyro(PADStatus& pad, int port, const P2GyroAim& gyro)
{
	p2gyro::Pointer& pointer = sGyroPointer[port];
	Game::Navi* navi         = navi_for_port(port);
	if (navi == nullptr) {
		pointer.recentre(); // this player has no captain: start afresh with the next one
		return;
	}
	if (pad.err != PAD_ERR_NONE || Game::naviMgr->mNaviParms == nullptr) {
		return;
	}
	Camera* camera = navi->mCamera;
	float x0, y0, x1, y1;
	if (!camera_rect(camera, x0, y0, x1, y1)) {
		return;
	}
	Matrixf* view = camera->getViewMatrix(false);
	if (view == nullptr) {
		return;
	}
	const Vector3f naviPos = navi->getPosition();
	const float maxRadius  = Game::naviMgr->mNaviParms->mNaviParms.mMaxCursorMoveRadius();
	const p2gyro::Pointer before = pointer;
	if (gyro.recentre || !pointer.placed) {
		// Just ahead of the captain: half the cursor's reach.
		pointer.recentre();
		float point[3] = { 0.0f, naviPos.y, 0.0f };
		float ndcX = 0.0f, ndcY = 0.0f;
		p2gyro::rest_point(view->mMatrix.mtxView, naviPos.x, naviPos.z, maxRadius * 0.5f, point[0], point[2]);
		if (p2pointer::project(view->mMatrix.mtxView, camera->mViewAngle, camera->mAspectRatio, point, ndcX, ndcY)) {
			pointer.set((ndcX + 1.0f) * 0.5f, (1.0f - ndcY) * 0.5f);
			pointer.placed = true;
		}
	} else {
		pointer.move(gyro.right, gyro.up, camera->mAspectRatio);
	}
	Vector3f ground;
	if (!ground_under_view(navi, pointer.x, pointer.y, ground)) {
		// Above the horizon: stay where it was, or start afresh if the camera moved under it.
		pointer = before;
		if (!ground_under_view(navi, pointer.x, pointer.y, ground)) {
			pointer.recentre();
			if (!ground_under_view(navi, pointer.x, pointer.y, ground)) {
				return;
			}
		}
	}
	const float dx         = ground.x - naviPos.x;
	const float dz         = ground.z - naviPos.z;
	const p2pointer::Packed packed = p2pointer::pack(dx, dz, maxRadius);
	pad.analogA = packed.angle;
	pad.analogB = packed.radius;

	// The cursor stops at its longest reach. Keep the pointer there with it, so turning back moves
	// the cursor at once instead of first undoing the turn that went too far.
	const float distance = std::sqrt(dx * dx + dz * dz);
	if (distance > maxRadius) {
		const float k        = maxRadius / distance;
		const float point[3] = { naviPos.x + dx * k, ground.y, naviPos.z + dz * k };
		float ndcX = 0.0f, ndcY = 0.0f;
		if (p2pointer::project(view->mMatrix.mtxView, camera->mViewAngle, camera->mAspectRatio, point, ndcX, ndcY)) {
			pointer.set((ndcX + 1.0f) * 0.5f, (1.0f - ndcY) * 0.5f);
		}
	}
	log_aim("gyro-aim", port, pointer.x, pointer.y, navi, ground, packed);
}

// Packs the cursor under the mouse.
void aim_mouse(PADStatus& pad, int port, float fx, float fy)
{
	Game::Navi* navi = navi_for_port(port);
	if (navi == nullptr || pad.err != PAD_ERR_NONE || Game::naviMgr->mNaviParms == nullptr) {
		return;
	}
	Vector3f ground;
	if (!ground_under_pointer(navi, fx, fy, ground)) {
		return;
	}
	const Vector3f naviPos = navi->getPosition();
	const float maxRadius  = Game::naviMgr->mNaviParms->mNaviParms.mMaxCursorMoveRadius();
	const p2pointer::Packed packed = p2pointer::pack(ground.x - naviPos.x, ground.z - naviPos.z, maxRadius);
	pad.analogA = packed.angle;
	pad.analogB = packed.radius;
	log_aim("pointer-aim", port, fx, fy, navi, ground, packed);
}

} // namespace

extern "C" void p2_game_pointer_aim(PADStatus* status)
{
	// Read on every call, so a turn made in a menu or a cutscene does not add up for later.
	P2GyroAim gyro[PAD_MAX_CONTROLLERS];
	bool gyroOn[PAD_MAX_CONTROLLERS];
	bool any           = false;
	const bool inField = p2_game_in_field() != 0;
	for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
		gyroOn[port] = p2_host_gyro_aim(port, &gyro[port]) != 0;
		any |= gyroOn[port];
		if (!inField || gyro[port].fresh) {
			// A new level or a new controller: the cursor starts ahead of the captain.
			sGyroPointer[port].recentre();
			sAimOwner[port] = p2gyro::Owner();
		}
	}
	float fx = 0.0f, fy = 0.0f;
	int mousePort    = 0;
	const bool mouse = p2_host_pointer_aim(&fx, &fy, &mousePort) && mousePort >= 0 && mousePort < PAD_MAX_CONTROLLERS;
	if (!mouse && !any) {
		return;
	}
	// Online play sends only buttons, sticks and triggers (mppm::session::Input, 8 bytes a seat), so
	// the aim would not reach the other peers: Classic aim there until the wire carries it. Record
	// and replay runs keep the whole PADStatus (net.cpp encode_slot), so they are fine.
	if (p2_net_active() && !p2_net_harness()) {
		return;
	}
	if (!p2_game_field_play()) {
		return;
	}
	if (mouse && mousePort != 0 && navi_for_port(mousePort) == nullptr) {
		// A keyboard left on another player's port from a 2-player game: in a 1-player game the
		// mouse aims for Player 1.
		mousePort = 0;
	}
	for (int port = 0; port < PAD_MAX_CONTROLLERS; ++port) {
		const bool here = mouse && port == mousePort;
		if (sAimOwner[port].mouse(here, fx, fy, gyroOn[port], gyro[port].moved || gyro[port].recentre)) {
			aim_mouse(status[port], port, fx, fy);
		} else if (gyroOn[port]) {
			aim_gyro(status[port], port, gyro[port]);
		}
	}
}

// Navi::makeVelocity: the cursor offset this captain's pad asks for, when it carries pointer aim.
// Deterministic: bytes from the exchanged pad state, the game's own tables for sin and cos.
bool p2_pointer_aim_offset(Game::Navi* navi, float* offsetX, float* offsetZ)
{
	Controller* pad = navi->mController1;
	if (pad == nullptr || !p2pointer::active(pad->getAnalogB())) {
		return false;
	}
	const float maxRadius = navi->getParms()->mNaviParms.mMaxCursorMoveRadius();
	const float angle     = p2pointer::unpack_angle(pad->getAnalogA());
	const float radius    = p2pointer::unpack_radius(pad->getAnalogB(), maxRadius);
	if (radius < 1.0f && navi->mWhistle != nullptr) {
		// Pointing at the captain: no direction to give, so the cursor (and the way he
		// faces) stays where it was instead of snapping to angle 0.
		*offsetX = navi->mWhistle->mNaviOffsetVec.x;
		*offsetZ = navi->mWhistle->mNaviOffsetVec.z;
		return true;
	}
	*offsetX = radius * pikmin2_sinf(angle);
	*offsetZ = radius * pikmin2_cosf(angle);
	return true;
}
