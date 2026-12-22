// Mouse pointer aim, game side (port/include/p2_pointer_aim.h has the design). Built with the game
// (CMakeLists.txt: port/game/*) so it can read the captains and their cameras.
//
// Encode: once per pad read, before the netplay exchange, find the captain the mouse player
// controls, cast a ray from that captain's camera through the mouse, and pack where it meets the
// ground (as an offset from the captain) into the port's analogA / analogB. Local only: the result
// is ordinary pad state from here on.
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

#include "p2_host.h"
#include "p2_mouse_look.h"
#include "p2_pointer_aim.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

extern "C" int p2_game_field_play(void); // port/game/pad_menu_layout.cpp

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

// The ground point under the mouse (fx, fy: fraction of the picture) as seen by `navi`'s camera.
bool ground_under_pointer(Game::Navi* navi, float fx, float fy, Vector3f& out)
{
	Camera* camera = navi->mCamera;
	Matrixf* view  = camera->getViewMatrix(false);
	if (view == nullptr) {
		return false;
	}
	float x0, y0, x1, y1;
	if (!camera_rect(camera, x0, y0, x1, y1) || !(x1 > x0 && y1 > y0)) {
		return false;
	}
	if (fx < x0 || fx >= x1 || fy < y0 || fy >= y1) {
		return false; // over the other player's half
	}
	const float ndcX = (fx - x0) / (x1 - x0) * 2.0f - 1.0f;
	const float ndcY = 1.0f - (fy - y0) / (y1 - y0) * 2.0f;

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

// Mouse Look's cursor: x to the right of `navi` and y toward the camera, times maxRadius, on the ground.
bool ground_from_view(Game::Navi* navi, float x, float y, float maxRadius, Vector3f& out)
{
	Matrixf* view = navi->mCamera->getViewMatrix(false);
	if (view == nullptr) {
		return false;
	}
	// The view matrix rows are the camera's right, up and back axes.
	const float backX = view->mMatrix.mtxView[2][0];
	const float backZ = view->mMatrix.mtxView[2][2];
	const float len   = std::sqrt(backX * backX + backZ * backZ);
	if (!(len > 1.0e-3f)) {
		return false;
	}
	const float bx = backX / len * maxRadius, bz = backZ / len * maxRadius;
	out = navi->getPosition();
	out.x += bz * x + bx * y; // right = (back.z, -back.x)
	out.z += bz * y - bx * x;
	return true;
}

} // namespace

extern "C" void p2_game_pointer_aim(PADStatus* status)
{
	// Online play sends only buttons, sticks and triggers (mppm::session::Input, 8 bytes a seat), so
	// the aim would not reach the other peers: Classic aim there until the wire carries it. Record
	// and replay runs keep the whole PADStatus (net.cpp encode_slot), so they are fine.
	const bool online = p2_net_active() && !p2_net_harness();
	const bool field  = !online && p2_game_field_play() != 0;
	// Mouse Look (p2_mouse_look.h) also needs to know when play stops, to let the pointer go.
	P2MouseLook look = {};
	static bool sHeldL = false;
	const bool heldL   = (status[p2_host_mouse_port()].button & PAD_TRIGGER_L) != 0;
	const bool looking = p2_host_mouse_look(field ? 1 : 0, heldL && !sHeldL ? 1 : 0, &look) != 0;
	sHeldL             = heldL;
	if (!field) {
		return;
	}
	float fx = look.fx, fy = look.fy;
	int port = look.port;
	if (!looking && p2_host_pointer_aim(&fx, &fy, &port)) {
		look.aim = 1;
	}
	if ((!look.aim && !look.look) || port < 0 || port >= PAD_MAX_CONTROLLERS) {
		return;
	}
	Game::Navi* navi = navi_for_port(port);
	if (navi == nullptr && port != 0) {
		// A keyboard left on another player's port from a 2-player game: in a 1-player game the
		// mouse aims for Player 1.
		port = 0;
		navi = navi_for_port(port);
	}
	PADStatus& pad = status[port];
	if (navi == nullptr || pad.err != PAD_ERR_NONE || Game::naviMgr->mNaviParms == nullptr) {
		return;
	}
	if (look.look) {
		pad.button |= p2look::kFlag;
		pad.triggerLeft  = look.turn;
		pad.triggerRight = look.tilt;
	}
	Vector3f ground;
	const float maxRadius = Game::naviMgr->mNaviParms->mNaviParms.mMaxCursorMoveRadius();
	if (!look.aim
	    || !(look.relative ? ground_from_view(navi, fx, fy, maxRadius, ground) : ground_under_pointer(navi, fx, fy, ground))) {
		return;
	}
	const Vector3f naviPos = navi->getPosition();
	float offX             = ground.x - naviPos.x;
	float offZ             = ground.z - naviPos.z;
	if (look.look) {
		// The view this was picked in turns to the right by `turn` this tick; take the cursor along.
		const float turn = p2look::unpack(look.turn);
		const float s = pikmin2_sinf(turn), c = pikmin2_cosf(turn);
		const float x = offX * c - offZ * s;
		offZ          = offX * s + offZ * c;
		offX          = x;
	}
	const p2pointer::Packed packed = p2pointer::pack(offX, offZ, maxRadius);
	pad.analogA = packed.angle;
	pad.analogB = packed.radius;

	// MPPM_POINTER_AIM_LOG=1: once a second, the captain, the ground under the pointer and where the
	// cursor (the whistle) ended up last tick, for headless checks.
	static const bool sLog = std::getenv("MPPM_POINTER_AIM_LOG") != nullptr;
	static int sLogCount   = 0;
	if (sLog && (sLogCount++ % 60) == 0) {
		const Vector3f cursor = navi->mWhistle != nullptr ? navi->mWhistle->mPosition : naviPos;
		std::fprintf(stderr, "[pointer-aim] port %d pick %.3f,%.3f navi %.1f,%.1f,%.1f ground %.1f,%.1f,%.1f cursor %.1f,%.1f,%.1f bytes %u,%u\n",
		             port, fx, fy, naviPos.x, naviPos.y, naviPos.z, ground.x, ground.y, ground.z, cursor.x, cursor.y, cursor.z,
		             packed.angle, packed.radius);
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
