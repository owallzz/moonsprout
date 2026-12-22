// Gyro aiming (input.gyroAim, docs/launcher/SETTINGS.md 4): tilting a controller that has a gyro
// moves the throw cursor.
//
// Each player with such a controller has a pointer on their view of the game, as a mouse would be.
// Turning the controller moves it (host side: port/launcher/gyro_aim_host.cpp), and from there it is
// mouse pointer aim: port/game/pointer_aim.cpp finds the ground under it and packs the cursor into
// PADStatus.analogA / analogB before the netplay exchange (port/include/p2_pointer_aim.h). Nothing
// here runs on another peer or in a replay.
//
// SDL's gyro axes, in rad/s with the controller held flat: data[0] pitch (positive = the front edge
// tilts up), data[1] yaw (positive = turning left).
#pragma once

#ifdef __cplusplus
#include <cmath>
#include <cstdint>

namespace p2gyro {

// Turns the samples of one controller into motion, minus the sensor's own drift.
class Integrator {
public:
    // One sample: rates in rad/s, and how long it stands for in seconds.
    void add(float pitch, float yaw, float dt)
    {
        if (!(dt > 0.0f) || !(std::fabs(pitch) < kMaxRate) || !(std::fabs(yaw) < kMaxRate)) {
            return; // the first sample, or not a number
        }
        if (dt > kMaxStep) {
            dt = kMaxStep; // a gap (a load, a sleepy wireless link) is not one long turn
        }
        calibrate(pitch, yaw, dt);
        pitch -= mBiasPitch;
        yaw -= mBiasYaw;
        // Slow motion counts for less, so a hand's tremor does not shake the cursor.
        const float rate  = std::sqrt(pitch * pitch + yaw * yaw);
        const float scale = rate < kSteadyRate ? rate / kSteadyRate : 1.0f;
        mRight -= yaw * scale * dt;
        mUp += pitch * scale * dt;
    }

    // The motion since the last call, in radians: right and up are positive.
    void take(float& right, float& up)
    {
        right  = mRight;
        up     = mUp;
        mRight = 0.0f;
        mUp    = 0.0f;
    }

    float bias_pitch() const { return mBiasPitch; }
    float bias_yaw() const { return mBiasYaw; }

private:
    static constexpr float kMaxRate     = 100.0f; // rad/s; no controller reports this much
    static constexpr float kMaxStep     = 0.05f;
    static constexpr float kSteadyRate  = 0.035f; // 2 degrees a second
    static constexpr float kStillTime   = 1.0f;   // a controller this long at rest...
    static constexpr float kStillSpread = 0.02f;  // ...whose rates stay within this...
    static constexpr float kMaxBias     = 0.1f;   // ...and this close to 0 is lying still: that is drift

    void calibrate(float pitch, float yaw, float dt)
    {
        if (mTime <= 0.0f) {
            mMinPitch = mMaxPitch = pitch;
            mMinYaw = mMaxYaw = yaw;
            mSumPitch = mSumYaw = 0.0f;
        }
        mMinPitch = pitch < mMinPitch ? pitch : mMinPitch;
        mMaxPitch = pitch > mMaxPitch ? pitch : mMaxPitch;
        mMinYaw   = yaw < mMinYaw ? yaw : mMinYaw;
        mMaxYaw   = yaw > mMaxYaw ? yaw : mMaxYaw;
        if (mMaxPitch - mMinPitch > kStillSpread || mMaxYaw - mMinYaw > kStillSpread) {
            mTime = 0.0f;
            return;
        }
        mTime += dt;
        mSumPitch += pitch * dt;
        mSumYaw += yaw * dt;
        if (mTime < kStillTime) {
            return;
        }
        const float meanPitch = mSumPitch / mTime;
        const float meanYaw   = mSumYaw / mTime;
        mTime                 = 0.0f;
        if (std::fabs(meanPitch) < kMaxBias && std::fabs(meanYaw) < kMaxBias) {
            mBiasPitch = meanPitch;
            mBiasYaw   = meanYaw;
        }
    }

    float mRight = 0.0f, mUp = 0.0f;
    float mBiasPitch = 0.0f, mBiasYaw = 0.0f;
    float mTime = 0.0f; // of the current still stretch
    float mMinPitch = 0.0f, mMaxPitch = 0.0f, mMinYaw = 0.0f, mMaxYaw = 0.0f;
    float mSumPitch = 0.0f, mSumYaw = 0.0f;
};

// A player's pointer, as fractions of their view (0..1, +Y down).
struct Pointer {
    // Until the game has placed it (rest_point), the middle.
    static constexpr float kRestX = 0.5f;
    static constexpr float kRestY = 0.5f;
    // At 100% a 30 degree turn crosses the view.
    static constexpr float kWidthsPerRadian = 1.909859f;

    float x = kRestX;
    float y = kRestY;
    bool placed = false; // false: the game puts it just ahead of the captain before the next use

    void recentre()
    {
        x      = kRestX;
        y      = kRestY;
        placed = false;
    }

    // right, up: radians. aspect: the view's width / height, so both directions feel the same.
    void move(float right, float up, float aspect)
    {
        set(x + right * kWidthsPerRadian, y - up * kWidthsPerRadian * aspect);
    }

    void set(float nx, float ny)
    {
        if (!(nx == nx) || !(ny == ny)) {
            return;
        }
        x = clamp01(nx);
        y = clamp01(ny);
    }

private:
    static float clamp01(float v) { return v < 0.0f ? 0.0f : v > kEdge ? kEdge : v; }
    static constexpr float kEdge = 0.9999f; // the picture is 0 <= f < 1
};

// Where a recentred cursor goes: `distance` from the captain, away from the camera (view: its 3x4
// view matrix). The camera's up and forward axes point the same way along the ground, and at least
// one of them is never vertical.
inline void rest_point(const float view[3][4], float captainX, float captainZ, float distance, float& x, float& z)
{
    const float fx  = view[1][0] - view[2][0];
    const float fz  = view[1][2] - view[2][2];
    const float len = std::sqrt(fx * fx + fz * fz);
    const float k   = len > 1.0e-4f ? distance / len : 0.0f;
    x               = captainX + fx * k;
    z               = captainZ + fz * k;
}

// Which of the mouse and the gyro aims for a player who has both: the one that moved last.
class Owner {
public:
    bool mouse(bool mousePresent, float fx, float fy, bool gyroEngaged, bool gyroMoved)
    {
        if (!mousePresent) {
            mSeen  = false;
            mMouse = false;
            return false;
        }
        const bool moved = !mSeen || std::fabs(fx - mX) > kMoved || std::fabs(fy - mY) > kMoved;
        mSeen            = true;
        mX               = fx;
        mY               = fy;
        if (moved || !gyroEngaged) {
            mMouse = true;
        } else if (gyroMoved) {
            mMouse = false;
        }
        return mMouse;
    }

private:
    static constexpr float kMoved = 0.001f;
    bool mSeen = false, mMouse = false;
    float mX = 0.0f, mY = 0.0f;
};

} // namespace p2gyro

extern "C" {
#endif

typedef struct P2GyroAim {
    float right;  // radians turned since the last read, times the sensitivity
    float up;
    int recentre; // the recentre button went down
    int fresh;    // the gyro takes the cursor from this read on: its first turn, or a new controller
    int moved;    // the controller really turned (more than a hand's tremor)
} P2GyroAim;

// Host side, port/launcher/gyro_aim_host.cpp. Once per port and pad read. 1 when gyro aim should
// drive this port's cursor: the setting is on, its controller has a gyro and has been turned since
// it was connected, and no launcher window is open.
int p2_host_gyro_aim(int port, P2GyroAim* out);

#ifdef __cplusplus
}
#endif
