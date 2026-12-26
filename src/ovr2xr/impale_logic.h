// impale_logic.h - R2 / R3: a thing on a spike (plan 2026-12-15-spiked-props-and-carts.md). Pure, engine-free. Tests: tests/impale_logic_test.cpp.
// The body is threaded on the bar like a bead: across the bar it is held, along the bar only the friction of the hole holds it. So it comes off
// by being pulled along the bar harder than that, goes deeper when it is pushed harder than that, and nothing has to decide when it "breaks".
#pragma once
#include <cmath>
#include "physhold_logic.h"

namespace impale {

using hold::V3; using hold::Q; using hold::Body; using hold::Row;
using hold::Add; using hold::Sub; using hold::Mul; using hold::Dot; using hold::Cross; using hold::Len; using hold::Norm; using hold::Rot;

struct Spit {
    bool  on = false, carried = false;   // carried: another body holds the bar, not the world
    V3    hole, way;          // the hole in the body and the bar's direction through it (out of its tip), in the BODY's frame
    V3    tip, axis;          // the bar's tip and direction, in the CARRIER's body frame (no carrier: the world)
    float holdN = 0.0f, holdNPerM = 0.0f;   // the friction: at the skin, and per metre the bar is in
    float inN = 0.0f;         // how much more it takes to go deeper
    float maxM = 0.3f;        // the bar stands out this far: no deeper
    float goM = 0.0f, goMps = 0.0f;         // the energy it came with still drives it: until this deep, this fast (0 = it has stopped)
    float seatM = 0.0f;       // where on the bar it sits (Seat); 0 = not yet
    float turnNm = 60.0f;     // what the hole holds against leaning off the bar
    float spinNm = 2.0f;      // ... and against turning about it
};
constexpr float kAcrossN = 4000.0f, kAcrossHz = 10.0f, kTurnHz = 6.0f, kDriveN = 6000.0f, kMostPullN = 380.0f;
constexpr float kOutOfBarMps = 0.5f;

inline float PullN(const Spit& s, float depthM) { return std::fmin(kMostPullN, s.holdN + s.holdNPerM * std::fmax(0.0f, depthM)); }
// How deep the bar is in, from both bodies' poses. tipW / axisW / holeW: where they are in the world (each may be null).
inline float Depth(const Spit& s, const Body& a, const Body* b, V3* tipW = nullptr, V3* axisW = nullptr, V3* holeW = nullptr)
{
    const V3 T = b ? Add(b->pos, Rot(b->q, s.tip)) : s.tip, u = b ? Rot(b->q, s.axis) : s.axis, H = Add(a.pos, Rot(a.q, s.hole));
    if (tipW) { *tipW = T; }
    if (axisW) { *axisW = u; }
    if (holeW) { *holeW = H; }
    return Dot(Sub(T, H), u);
}
// Row k: l.(v of a at the hole - v of b there) + ... ; la / lb = the lever arms' rows. Off (false) = it does nothing.
inline bool Rows(const Spit& s, const Body& a, const Body* b, float h, Row out[6], V3 otherA[6])
{
    hold::NoRows(out);
    for (int k = 0; k < 6; ++k) { otherA[k] = V3{}; }
    if (!s.on || !(h > 1e-4f) || !(a.mass > 0.01f) || (b && !(b->mass > 0.01f))) { return false; }
    V3 T, u, H;
    const float d = Depth(s, a, b, &T, &u, &H);
    if (!std::isfinite(d) || !hold::Finite(H) || std::fabs(Len(u) - 1.0f) > 0.02f || d <= 0.0f) { return false; }
    const V3 e1 = Norm(Cross(std::fabs(u.x) < 0.8f ? V3{ 1, 0, 0 } : V3{ 0, 1, 0 }, u)), e2 = Cross(u, e1);
    const V3 ra = Sub(H, a.pos), rb = b ? Sub(H, b->pos) : V3{};
    const auto inv = [&](const Row& r, const V3& o) {   // what one newton does: 1 / the mass this row feels
        float im = Dot(r.l, r.l) / a.mass + Dot(r.a, hold::InvI(a, r.a));
        if (b) { im += Dot(r.l, r.l) / b->mass + Dot(o, hold::InvI(*b, o)); }
        return im;
    };
    Row o[6];
    V3 oa[6];
    const V3 off = Sub(Sub(T, Mul(u, d)), H);   // from the hole to the bar, across it
    const V3 dir[3] = { e1, e2, u };
    for (int k = 0; k < 3; ++k) {
        o[k].l = dir[k];
        o[k].a = Cross(ra, dir[k]);
        oa[k] = b ? Cross(rb, dir[k]) : V3{};
        const float im = inv(o[k], oa[k]);
        if (!(im > 0.0f) || !std::isfinite(im)) { return false; }
        if (k < 2) { hold::Soft(o[k], Dot(off, dir[k]), 0.0f, 1.0f / im, kAcrossHz, 1.0f, kAcrossN, 1.0f, h); continue; }
        // along the bar: +u = off it. Dry friction: it asks for no speed at all and has only so much force for that.
        const float f = PullN(s, d);
        o[k].cfm = 2e-5f * im;
        o[k].c = s.seatM > 0.0f ? -0.5f * (s.seatM - d) / h : 0.0f;
        o[k].lo = -f;
        o[k].hi = f + s.inN;
        if (d >= s.maxM) { o[k].hi = kDriveN; o[k].c = std::fmin(kOutOfBarMps, (d - s.maxM) / h); }
        else if (s.goMps > 0.0f && d < s.goM) { o[k].c = -std::fmin(s.goMps, 0.5f * (s.goM - d) / h); o[k].lo = -kDriveN; o[k].hi = kDriveN; }   // and slows it down again before it is there
    }
    const V3 lean = Cross(Rot(a.q, s.way), u);   // turns the body's hole onto the bar
    const V3 turn[3] = { e1, e2, u };
    for (int k = 0; k < 3; ++k) {
        o[3 + k].a = turn[k];
        oa[3 + k] = b ? turn[k] : V3{};
        const float im = inv(o[3 + k], oa[3 + k]);
        if (!(im > 1e-7f) || !std::isfinite(im)) { return false; }
        if (k < 2) { hold::Soft(o[3 + k], Dot(lean, turn[k]), 0.0f, 1.0f / im, kTurnHz, 1.0f, s.turnNm, 1.0f, h); continue; }
        o[5].cfm = 2e-5f * im;
        o[5].lo = -s.spinNm;
        o[5].hi = s.spinNm;
    }
    for (int k = 0; k < 6; ++k) { out[k] = o[k]; otherA[k] = oa[k]; }
    return true;
}

// Where it sits: the friction holds it THERE, not only still - on a barrel that rolls, the engine's straight steps of 20 ms alone would walk it off the bar
// (5 mm a step at 7 rad/s). The place gives way only when the thing has really slipped. Once per game update; true = it moved: tell the joint.
constexpr float kSeatM = 0.02f;
inline bool Seat(Spit& s, float depthM)
{
    if (s.goMps > 0.0f || !(depthM > 0.0f)) { return false; }
    const float to = s.seatM <= 0.0f ? depthM : std::fmax(depthM - kSeatM, std::fmin(depthM + kSeatM, s.seatM));
    if (to == s.seatM) { return false; }
    s.seatM = to;
    return true;
}

// WHAT IT MUST NOT TOUCH while it is on a bar. The bar holds it where it is; whatever else is in that place and cannot give way pushes back with all the
// force there is: test 48's barrel, 275 N heavy, loaded its bar with 3.5 to 7.3 kN at rest (the test has it: a bar 2 to 6 cm inside it does that).
//   The rebar in one prop are up to three bundles, separate objects, 0.27 m apart at most; those of another prop are 0.70 m away at least.
constexpr float kSisterM = 0.45f;
// Is the bar loaded by more than the thing's weight and a pull of the hands, for a while? Then it is looked up what it touches.
struct Strain { unsigned long long since = 0; };
constexpr unsigned long long kStrainMs = 300;
inline bool Strained(Strain& s, float forceN, float kg, unsigned long long now)
{
    if (!(forceN > 100.0f + 3.0f * 9.81f * kg)) { s.since = 0; return false; }
    if (!s.since) { s.since = now; }
    return now - s.since >= kStrainMs;
}

// Two bodies that meet: the mass behind the blow. carrierKg <= 0 = the world (it does not give way).
inline float BlowKg(float kg, float carrierKg) { return carrierKg > 0.0f ? kg * carrierKg / (kg + carrierKg) : kg; }

// ---- what it was doing just before: the engine has already stopped it on the tip by the time we look ----
struct Motion { V3 v, w, at; };    // of a body, at a point
struct Memory { const void* obj = nullptr; int id = -1, body = -1; Motion m[2]; double t[2] = { -1.0, -1.0 }; };
constexpr double kRememberS = 0.07;
inline void Note(Memory& k, const Motion& now, double t)
{
    if (k.t[0] < 0.0 || t - k.t[0] >= 0.02) { k.m[1] = k.m[0]; k.t[1] = k.t[0]; k.m[0] = now; k.t[0] = t; }
}
inline V3 At(const Motion& m, V3 p) { return Add(m.v, Cross(m.w, Sub(p, m.at))); }
// Its velocity at p as it came: of now and the last moments the one that goes most against the tip.
inline V3 Came(const Memory& k, const Motion& now, V3 p, V3 tipAxis, double t)
{
    V3 best = At(now, p);
    for (int i = 0; i < 2; ++i) {
        if (k.t[i] < 0.0 || t - k.t[i] > kRememberS) { continue; }
        const V3 v = At(k.m[i], p);
        if (Dot(v, tipAxis) < Dot(best, tipAxis)) { best = v; }
    }
    return best;
}

// ---- PO1 (round 17): no work for still things ----
// A bar goes into a thing only when the tip comes at it faster than floorMps along the bar (impale.cpp Fastest: against = (carrier's v at the tip -
// the thing's v as it came) . axis, and only against > floorMps goes on). |against| <= |carrier's v| + |the thing's v|, so when that sum is at most the
// floor nothing can pass, and the shape and line tests are skipped. Exact: it skips only what would have been refused.
// The fastest the body's point p goes, of now and the moments Came looks at.
inline float FastestAt(const Memory& k, const Motion& now, V3 p, double t)
{
    float s = Len(At(now, p));
    for (int i = 0; i < 2; ++i) {
        if (k.t[i] < 0.0 || t - k.t[i] > kRememberS) { continue; }
        s = std::fmax(s, Len(At(k.m[i], p)));
    }
    return s;
}
inline bool TooSlow(float carrierMps, float bodyMps, float floorMps) { return !(carrierMps + bodyMps > floorMps); }
// When the bundles of one update still cost more than this, the next update goes on with the bundle after the last one done (a bundle missed for an
// update keeps its 70 ms memory, so what came at it fast is still known when it is looked at).
constexpr double kBudgetUs = 1000.0;
inline int NextTurn(int start, int done, int n, bool cut) { return cut && n > 0 && done > 0 ? (start + done) % n : 0; }

// ---- R4: a rebar pulled out of its barrel ----
// One hand cannot do it. Two must pull along the bar, off the barrel, with this much between them, for this long without letting up.
constexpr float kBarGripM = 0.07f, kOutN = 560.0f, kOutS = 0.6f, kHandStretchM = 0.12f, kBarLoseM = 0.45f;
struct Pull { float u = 0.0f; };   // 0..1: how far it has come loose
// s = how far each hand's palm is past its place on the bar, along it (m; off the barrel = +); grips = how many hold it. Returns the force.
inline float PullForceN(const float s[2], const bool grips[2], float handN)
{
    float f = 0.0f;
    for (int h = 0; h < 2; ++h) { if (grips[h] && s[h] > 0.0f) { f += handN * std::fmin(1.0f, s[h] / kHandStretchM); } }
    return f;
}
inline bool PullStep(Pull& p, float forceN, bool both, float dt)
{
    const bool works = both && forceN >= kOutN;
    p.u = std::fmax(0.0f, p.u + (works ? dt / kOutS : -2.0f * dt / kOutS));
    return p.u >= 1.0f;
}
// The point of the segment a -> b nearest p: 0..1.
inline float Along(V3 a, V3 b, V3 p)
{
    const V3 d = Sub(b, a);
    const float l = Dot(d, d);
    return l > 1e-8f ? std::fmax(0.0f, std::fmin(1.0f, Dot(Sub(p, a), d) / l)) : 0.0f;
}

}  // namespace impale
