// door_logic.h - D1b: reading the game's own door swing (which of its floats is the angle), and the angle a hand gives a door. No engine.
#pragma once
#include <cmath>

namespace doorlogic {

// ---- the probe (step 3a) ----
// Did this word ramp, one way only, to where a finished swing ends: 90 (degrees), 1.5708 (radians), 1 (progress) or 0 (closing)?
// Both signs. nullptr = no. At least 4 different values, so a flag or a word that jumped once is none.
inline const char* RampTo(const float* v, int n)
{
    if (n < 4) { return nullptr; }
    int up = 0, down = 0;
    for (int i = 0; i < n; ++i) {
        if (!std::isfinite(v[i]) || std::fabs(v[i]) > 1000.0f || (v[i] != 0.0f && std::fabs(v[i]) < 1.0e-12f)) { return nullptr; }   // not a float's range
        if (i && v[i] > v[i - 1]) { ++up; }
        if (i && v[i] < v[i - 1]) { ++down; }
    }
    if ((up && down) || up + down < 3) { return nullptr; }
    const float a = std::fabs(v[0]), e = std::fabs(v[n - 1]), span = std::fabs(v[n - 1] - v[0]);
    if (std::fabs(e - 90.0f) < 2.0f && span > 45.0f) { return "90"; }
    if (std::fabs(e - 1.5708f) < 0.03f && span > 0.75f) { return "1.5708"; }
    if (std::fabs(e - 1.0f) < 0.02f && span > 0.4f) { return "1"; }
    if (e < 0.02f && a > 0.4f && a < 200.0f) { return "0"; }
    return nullptr;
}

// ---- the hand's angle (step 3; nothing calls it yet) ----
// The door turns about its own +Y through its origin (measured, D1): -90 .. +90 degrees. Points are in the CLOSED door's frame.
constexpr float kDeg = 57.2957795f;
constexpr float kMaxDeg = 90.0f;
constexpr float kSideDeg = 5.0f;      // the first degrees pick the side; let go under this = closed
constexpr float kMinArmM = 0.10f;     // nearer to the hinge than this a hand gives no angle

// the signed turn about +Y that takes a to b, seen from above; false = one of them is at the hinge
inline bool TurnDeg(const float a[3], const float b[3], float* deg)
{
    if (a[0] * a[0] + a[2] * a[2] < kMinArmM * kMinArmM || b[0] * b[0] + b[2] * b[2] < kMinArmM * kMinArmM) { return false; }
    *deg = std::atan2(a[2] * b[0] - a[0] * b[2], a[0] * b[0] + a[2] * b[2]) * kDeg;
    return true;
}

struct Hold {
    float at[3] = {};      // the hand at the take
    float deg0 = 0.0f;     // the door's angle then
    float raw = 0.0f;      // the hand's turn since, unwrapped (a hand past 180 does not flip the door)
    int   side = 0;        // -1 / +1 once picked
    float deg = 0.0f;      // the door's angle now
};
inline int SideOf(float deg) { return deg >= kSideDeg ? 1 : deg <= -kSideDeg ? -1 : 0; }
inline Hold Take(const float hand[3], float doorDeg)
{
    Hold h;
    for (int i = 0; i < 3; ++i) { h.at[i] = hand[i]; }
    h.deg0 = h.deg = std::fmax(-kMaxDeg, std::fmin(kMaxDeg, doorDeg));
    h.side = SideOf(h.deg);
    return h;
}
inline float Follow(Hold& h, const float hand[3])
{
    float t = 0.0f;
    if (!TurnDeg(h.at, hand, &t)) { return h.deg; }
    h.raw = t + 360.0f * std::round((h.raw - t) / 360.0f);
    const float want = h.deg0 + h.raw;
    if (!h.side) { h.side = SideOf(want); }
    const float lo = h.side > 0 ? 0.0f : -kMaxDeg, hi = h.side < 0 ? 0.0f : kMaxDeg;
    h.deg = std::fmax(lo, std::fmin(hi, want));
    return h.deg;
}
inline float LetGo(const Hold& h) { return std::fabs(h.deg) < kSideDeg ? 0.0f : h.deg; }

}  // namespace doorlogic
