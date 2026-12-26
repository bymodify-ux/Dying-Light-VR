// arrowpull_logic.h - B3: pull stuck arrows / bolts out by hand (plan 6.3 B3, B0 research 1.2 / 4). Engine-free; tests:
// tests/arrowpull_logic_test.cpp. Used by both sides: the plugin (physattach.cpp: the arrow's shaft from the game's own stick record)
// and the layer (stabstick.cpp: which stuck item a squeezing hand takes, and when the pull frees it).
//
// THE SHAFT. The game sticks an arrow (gamedll +ECF2E0) with its "Pierce" marker on a point along the shot direction: the real hit point
// on bones 1-4, the bone's extents centre on every other bone (B0 1.2 step 3), and stores the hit point and the shot direction in the
// bone's frame. So the arrow's buried tip is one of those two points; the one the arrow's own origin sits nearer the line through is it.
// The shaft runs back out of the body against the shot. Its depth in the body = how far back along the shot the line leaves the bone box.
//
// THE PULL (no timer - B0 3.4, Saints & Sinners): the closed hand is a stiff spring on the grabbed point; the force it puts on the shaft
// is that spring stretched ALONG the shaft's way out (a sideways tug does not pull an arrow out). Out when that force beats the tip's
// pull-out force (tip_logic.h PullOutN) and the hand is still moving out.
#pragma once
#include <cmath>
#include <cstring>
#include "tip_logic.h"

namespace arrowpull {

constexpr float kArrowLenM = 0.75f;      // a shaft (weapon_arrow_a..d ~ 0.7-0.8 m)
constexpr float kBoltLenM = 0.40f;       // a crossbow bolt
constexpr float kReachM = 0.08f;         // the grip within this of the shaft takes it (B0 recommendation 4: ~8 cm)
constexpr float kHandNPerM = 1200.0f;    // the closed hand as a spring on the grabbed point: 1 cm of stretch = 12 N
constexpr float kOutMinMps = 0.25f;      // still moving out along the shaft
constexpr float kDefaultDepthM = 0.06f;  // when the bone box is unreadable

inline tip::Tip ArrowTip() { return tip::Tip{ 0.008f, 0.15f, false }; }
inline tip::Tip BoltTip() { return tip::Tip{ 0.010f, 0.12f, false }; }

// 1 = an arrow, 2 = a bolt, 0 = neither. Mesh names as the game has them (any folder / case / ".msh"): weapon_arrow_*, *crossbow_bolt*.
inline int KindOfMesh(const char* m)
{
    if (!m || !*m) { return 0; }
    char b[128];
    size_t n = 0;
    for (; m[n] && n + 1 < sizeof(b); ++n) { b[n] = static_cast<char>(m[n] >= 'A' && m[n] <= 'Z' ? m[n] + 32 : m[n]); }
    b[n] = 0;
    if (std::strstr(b, "crossbow_bolt") || std::strstr(b, "_bolt_")) { return 2; }
    if (std::strstr(b, "weapon_arrow") || std::strstr(b, "wn_arrow")) { return 1; }
    return 0;
}
inline float LenOf(int kind) { return kind == 2 ? kBoltLenM : kArrowLenM; }

inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline float Norm(const float a[3]) { return std::sqrt(Dot(a, a)); }
inline bool Unit(const float a[3], float o[3])
{
    const float l = Norm(a);
    if (!(l > 1.0e-6f) || !std::isfinite(l)) { return false; }
    for (int k = 0; k < 3; ++k) { o[k] = a[k] / l; }
    return true;
}
// The distance of p from the segment a..b; *t = where along it (0 at a, 1 at b).
inline float SegDist(const float p[3], const float a[3], const float b[3], float* t = nullptr)
{
    const float ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, ap[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
    const float L2 = Dot(ab, ab);
    float u = L2 > 1.0e-12f ? Dot(ap, ab) / L2 : 0.0f;
    u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
    if (t) { *t = u; }
    const float d[3] = { ap[0] - ab[0] * u, ap[1] - ab[1] * u, ap[2] - ab[2] * u };
    return Norm(d);
}
// The distance of p from the infinite line through a along unit u.
inline float LineDist(const float p[3], const float a[3], const float u[3])
{
    const float ap[3] = { p[0] - a[0], p[1] - a[1], p[2] - a[2] };
    const float s = Dot(ap, u);
    const float d[3] = { ap[0] - u[0] * s, ap[1] - u[1] * s, ap[2] - u[2] * s };
    return Norm(d);
}
// Which of the two stick points is the buried tip: the one whose line (along the shot) the arrow's origin sits nearer. 0 = hit, 1 = centre.
inline int ChooseTip(const float origin[3], const float hit[3], const float centre[3], const float shotUnit[3])
{
    return LineDist(origin, centre, shotUnit) < LineDist(origin, hit, shotUnit) ? 1 : 0;
}
// A ray from a local point p back along local direction d: how far until it leaves the box [mn, mx] (0 = p already outside). The frame
// may be scaled: sc[k] = metres per local unit along axis k (the element matrix's column norms), so the answer is in metres.
inline float BoxExitM(const float p[3], const float d[3], const float mn[3], const float mx[3], const float sc[3])
{
    for (int k = 0; k < 3; ++k) { if (p[k] < mn[k] || p[k] > mx[k]) { return 0.0f; } }
    float tExit = 1.0e30f;
    for (int k = 0; k < 3; ++k) {
        if (std::fabs(d[k]) < 1.0e-9f) { continue; }
        const float t = d[k] > 0.0f ? (mx[k] - p[k]) / d[k] : (mn[k] - p[k]) / d[k];
        if (t < tExit) { tExit = t; }
    }
    if (tExit > 1.0e29f) { return 0.0f; }
    const float v[3] = { d[0] * tExit * sc[0], d[1] * tExit * sc[1], d[2] * tExit * sc[2] };
    return Norm(v);
}

// The shaft in the world: the buried tip and the unit way OUT of the body (against the shot); the outer end is tip + out * len.
struct Shaft { float tip[3]; float out[3]; float len; float depth; };
inline void OuterEnd(const Shaft& s, float e[3]) { for (int k = 0; k < 3; ++k) { e[k] = s.tip[k] + s.out[k] * s.len; } }
// How far the hand is from the part of the shaft OUTSIDE the body (the part a hand can close on).
inline float HandToShaft(const Shaft& s, const float hand[3])
{
    float a[3], e[3];
    for (int k = 0; k < 3; ++k) { a[k] = s.tip[k] + s.out[k] * s.depth; }
    OuterEnd(s, e);
    return SegDist(hand, a, e);
}

// ---- the pull ----
struct Pull {
    float alongM;     // the hand's stretch from the grabbed point along the way out (m; < 0 = pushing it in)
    float forceN;     // the spring's force along the shaft
    float needN;      // what pulls it out (x the bone / two-hand factors)
    float outMps;     // the hand's speed along the way out
    bool out;         // free
};
// grab: where on the shaft the hand closed (world, now - it follows the body); hand: the hand now; vHand: the hand's velocity.
// inBone: the tip is in a bone (x2); twoHands: the other hand on it too (/2).
// The same check on a known pull-out force (N, before the bone / two-hand factors) - test 38: a blade the tip model lodged comes out by
// force along the way it went in, like an arrow (the old 0.08 m yank rule pulled it out on the thrust's own follow-through).
inline Pull PullCheckN(const float grab[3], const float hand[3], const float vHand[3], const float outUnit[3], float pullOutN, bool inBone,
                       bool twoHands)
{
    Pull p{};
    const float d[3] = { hand[0] - grab[0], hand[1] - grab[1], hand[2] - grab[2] };
    p.alongM = Dot(d, outUnit);
    p.forceN = p.alongM > 0.0f ? kHandNPerM * p.alongM : 0.0f;
    p.needN = pullOutN * (inBone ? 2.0f : 1.0f) * (twoHands ? 0.5f : 1.0f);
    p.outMps = Dot(vHand, outUnit);
    p.out = p.forceN >= p.needN && p.outMps >= kOutMinMps;
    return p;
}
inline Pull PullCheck(const float grab[3], const float hand[3], const float vHand[3], const float outUnit[3], const tip::Tip& t,
                      float depthM, bool inBone, bool twoHands)
{
    return PullCheckN(grab, hand, vHand, outUnit, tip::PullOutN(t, depthM), inBone, twoHands);
}

}  // namespace arrowpull
