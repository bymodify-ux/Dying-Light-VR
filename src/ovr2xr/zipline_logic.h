// trace 20261201_2100 (climbing item 4): ziplines by hand - the pure geometry only (no game access). World is Y-up, metres.
// OUR gamedll (ENGINE_ARCHITECTURE §13): every zipline's record is A (start), B (end), D (unit A->B); the game grabs a line only on
// [A, B - 4.5 D] (+B19850 / +BD3C60: the last 4.5 m are never grabbed). Shape as the leoamaro01 fork's climbhand_logic.h ZipDistance.
#pragma once

#include "climbing_logic.h"

#include <cmath>

namespace dlvr {
namespace zipline {

using climbing::Vec3;

constexpr float kEndCutM = 4.5f;    // the game's own (+B19850 / +BD3C60)
constexpr float kReachM  = 0.30f;   // STARTING value: the hand to the cable (the fork's climb_reach_m, our pole_logic kReachM)

struct Line { Vec3 a{}, b{}, d{}; };

// The distance from p to the line's grabbable segment [A, B - kEndCutM D]; closest = that point. -1 when anything is not finite, D is
// not ~unit, or the segment is empty (a line shorter than the cut).
inline float GrabDistance(Vec3 p, const Line& l, Vec3& closest)
{
    closest = {};
    if (!climbing::Finite(p) || !climbing::Finite(l.a) || !climbing::Finite(l.b) || !climbing::Finite(l.d)) return -1.0f;
    const float dl = climbing::Length(l.d);
    if (!std::isfinite(dl) || dl < 0.9f || dl > 1.1f) return -1.0f;
    const Vec3 e = climbing::Sub(l.b, climbing::Mul(l.d, kEndCutM));
    const Vec3 seg = climbing::Sub(e, l.a);
    const float len2 = climbing::Dot(seg, seg);
    if (!std::isfinite(len2) || len2 < 1.0e-6f || climbing::Dot(seg, l.d) <= 0.0f) return -1.0f;
    float t = climbing::Dot(climbing::Sub(p, l.a), seg) / len2;
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    closest = climbing::Add(l.a, climbing::Mul(seg, t));
    const float dist = climbing::Length(climbing::Sub(p, closest));
    return std::isfinite(dist) ? dist : -1.0f;
}

// trace 20261201_2140 (item 4b, Jay: "Hands locked to the zipline whilst being used, I'll pose the hands" -> "Go with 1"): the CABLE
// frame of zipline_hold.inc (tools/zipline_hand_poses.py) in the world. F's columns (row-major): Z = the unit D (A -> B = the travel
// direction), Y = world up minus its along-D part (perpendicular to the cable, upward), X = Y x Z (the rider's LEFT - the clip frame's
// x). False on a non-finite / non-unit D or one within ~8.6 deg of vertical (no up across the cable).
inline bool CableFrame(Vec3 d, float F[9])
{
    if (!F || !climbing::Finite(d)) return false;
    const float dl = climbing::Length(d);
    if (!std::isfinite(dl) || dl < 0.9f || dl > 1.1f) return false;
    const Vec3 z = climbing::Mul(d, 1.0f / dl);
    Vec3 y{ -z.y * z.x, 1.0f - z.y * z.y, -z.y * z.z };
    const float yl = climbing::Length(y);
    if (!std::isfinite(yl) || yl < 0.15f) return false;
    y = climbing::Mul(y, 1.0f / yl);
    const Vec3 x{ y.y * z.z - y.z * z.y, y.z * z.x - y.x * z.z, y.x * z.y - y.y * z.x };
    const float f[9] = { x.x, y.x, z.x, x.y, y.y, z.y, x.z, y.z, z.z };
    for (int k = 0; k < 9; ++k) { if (!std::isfinite(f[k])) return false; F[k] = f[k]; }
    return true;
}

// A hand on the cable from its zipline_hold.inc row (hold: [0..2] the hand bone origin minus G, [3..11] its rotation, both in the
// cable frame): rot = F x hold rotation, origin = G + F x hold offset. False on a non-finite result.
inline bool HandOnCable(const float F[9], Vec3 g, const float hold[12], float rot[9], Vec3& origin)
{
    origin = {};
    if (!F || !hold || !rot || !climbing::Finite(g)) return false;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { rot[3 * r + c] = F[3 * r] * hold[3 + c] + F[3 * r + 1] * hold[6 + c] + F[3 * r + 2] * hold[9 + c]; }
    }
    origin = { g.x + F[0] * hold[0] + F[1] * hold[1] + F[2] * hold[2], g.y + F[3] * hold[0] + F[4] * hold[1] + F[5] * hold[2],
               g.z + F[6] * hold[0] + F[7] * hold[1] + F[8] * hold[2] };
    for (int k = 0; k < 9; ++k) { if (!std::isfinite(rot[k])) return false; }
    return climbing::Finite(origin);
}

// A hand's distance along the cable from the ride's point p (the game's ctrl +84): (g - p) . z (z = the unit D).
inline float AlongCable(Vec3 g, Vec3 p, Vec3 z) { return climbing::Dot(climbing::Sub(g, p), z); }

// The distance from p to the infinite line through a along the unit z.
inline float OffLine(Vec3 p, Vec3 a, Vec3 z)
{
    const Vec3 v = climbing::Sub(p, a);
    return climbing::Length(climbing::Sub(v, climbing::Mul(z, climbing::Dot(v, z))));
}

// The ride's hands still gripping: mask (bit i = climbing hand i) minus every hand whose squeeze read is VALID and <= gripOff. A failed
// read keeps the hand holding - a lost read never drops the player.
inline unsigned StillHolding(unsigned mask, const float sq[2], const bool valid[2], float gripOff)
{
    for (int i = 0; i < 2; ++i) {
        if ((mask & (1u << i)) && valid[i] && std::isfinite(sq[i]) && sq[i] <= gripOff) mask &= ~(1u << i);
    }
    return mask;
}

}  // namespace zipline
}  // namespace dlvr
