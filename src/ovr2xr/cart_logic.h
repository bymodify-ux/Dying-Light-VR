// cart_logic.h - R5: a shopping cart on its wheels (plan 2026-12-15-spiked-props-and-carts.md). Pure, engine-free. Tests: tests/cart_logic_test.cpp.
// The cart's mesh is rigid and its collision stands on two runners, so it would be dragged like a crate. The wheels are ours: six rows in the
// engine's solver. Four hold it up where the wheels meet the ground (they only push, so it tips and falls off an edge by itself); one stops the
// fixed rear wheels from going sideways; one is the little rolling friction. The front castors take no side force: that is what makes it steer
// when the handle behind the rear axle is pushed sideways.
#pragma once
#include <cmath>
#include "physhold_logic.h"

namespace cart {

using hold::V3; using hold::Q; using hold::Body; using hold::Row;
using hold::Add; using hold::Sub; using hold::Mul; using hold::Dot; using hold::Cross; using hold::Len; using hold::Norm; using hold::Rot;

constexpr int kWheels = 4;            // 0, 1 = rear (fixed), 2, 3 = front (castors)
constexpr float kRideM = 0.012f;      // the runners are held this far off the ground, or they would brake it
constexpr float kReachM = 0.06f;      // a wheel with the ground further below it than this hangs free
constexpr float kSunkM = 0.07f;      // ground higher than this above a wheel's foot is a kerb's top, not its ground: the cart bumps into it
constexpr float kRideHz = 9.0f, kRideZeta = 1.0f;
constexpr float kSideGrip = 0.8f, kRollDrag = 0.015f, kStillDrag = 0.05f;   // x the load on the wheels; standing still they stick a little (3 deg of slope)
constexpr float kUpright = 0.5f;      // its up against the world's: further over, the wheels are not under it

struct Wheels {
    bool  on = false;
    V3    foot[kWheels];              // the wheels' lowest points, body frame
    V3    roll, side, up;             // the cart's own directions, body frame
    bool  still = false;              // it stands
    bool  ground[kWheels] = {};
    V3    n[kWheels];                 // the normal of the ground under each wheel
    V3    at[kWheels];                // the ground's point
};

inline int Standing(const Wheels& w) { int n = 0; for (bool g : w.ground) { n += g; } return n; }
inline bool Rows(const Wheels& w, const Body& b, float h, Row out[6], float gravity = 9.81f)
{
    hold::NoRows(out);
    if (!w.on || !(h > 1e-4f) || !(b.mass > 0.01f) || !hold::Finite(b.pos) || Rot(b.q, w.up).y < kUpright || !Standing(w)) { return false; }
    Row o[6];
    for (int k = 0; k < 6; ++k) { o[k] = out[k]; }
    V3 n;
    int touching = 0, rear = 0;
    V3 mid, rearMid;
    for (int k = 0; k < kWheels; ++k) {
        if (!w.ground[k] || std::fabs(Len(w.n[k]) - 1.0f) > 0.02f) { continue; }
        const V3 r = Rot(b.q, w.foot[k]), p = Add(b.pos, r);
        const float gap = Dot(Sub(p, w.at[k]), w.n[k]) - kRideM;   // > 0: above where it rides
        if (!std::isfinite(gap) || gap > kReachM || gap < -kSunkM) { continue; }
        Row q;
        q.l = w.n[k];
        q.a = Cross(r, q.l);
        const float im = 1.0f / b.mass + Dot(q.a, hold::InvI(b, q.a));
        if (!(im > 0.0f) || !std::isfinite(im)) { continue; }
        hold::Soft(q, std::fmax(0.0f, -gap), 0.0f, 1.0f / im, kRideHz, kRideZeta, 6.0f * b.mass * gravity, 1.0f, h);
        if (gap > 0.0f) { q.c = -gap / h; }                         // it may come down that far in this step, not more
        else { q.c = std::fmin(q.c, 0.6f); }
        q.lo = 0.0f;
        o[k] = q;
        if (gap > 0.02f) { continue; }                              // in the air: no grip
        n = Add(n, w.n[k]);
        mid = Add(mid, r);
        ++touching;
        if (k < 2) { rearMid = Add(rearMid, r); ++rear; }
    }
    if (touching) {
        n = Norm(n);
        const float load = b.mass * gravity * static_cast<float>(touching) / kWheels;
        const auto flat = [&](V3 v) { return Norm(Sub(v, Mul(n, Dot(v, n)))); };
        const auto rub = [&](V3 dir, V3 at, float most) {
            Row q;
            q.l = dir;
            q.a = Cross(at, dir);
            const float im = 1.0f / b.mass + Dot(q.a, hold::InvI(b, q.a));
            q.cfm = 1e-4f * im;
            q.lo = -most;
            q.hi = most;
            return q;
        };
        const V3 side = flat(Rot(b.q, w.side)), roll = flat(Rot(b.q, w.roll));
        if (Len(side) > 0.5f && rear) { o[4] = rub(side, Mul(rearMid, 1.0f / static_cast<float>(rear)), kSideGrip * load); }
        if (Len(roll) > 0.5f) { o[5] = rub(roll, Mul(mid, 1.0f / static_cast<float>(touching)), (w.still ? kStillDrag : kRollDrag) * load); }
    }
    for (int k = 0; k < 6; ++k) { out[k] = o[k]; }
    return true;
}

// ---- the hand on the bar ----
// Walking hands bob: a hand that pushes a cart does not lift it. It carries at most this until it has gone up this far from where it took it.
constexpr float kBobM = 0.12f, kBobN = 40.0f;
inline float LiftN(float risenM, float handN)
{
    const float u = std::fmax(0.0f, std::fmin(1.0f, (risenM - kBobM) / 0.08f));
    return kBobN + (handN - kBobN) * u;
}

// ---- the load ----
// What lies in the basket is taken along a little more firmly than bare wire would: the force that brings it to the basket's own speed, at most this
// share of its weight. Anything faster than kStaysMps against the basket is on its way out (or in) and is left alone.
constexpr float kCarryHz = 6.0f, kCarryShare = 0.6f, kStaysMps = 2.0f;
inline V3 CarryForce(V3 vLoad, V3 vBasket, float kg, float gravity = 9.81f)
{
    V3 d = Sub(vBasket, vLoad);
    const float s = Len(d), most = kCarryShare * kg * gravity;
    if (!(s > 0.01f) || s > kStaysMps || !(kg > 0.0f)) { return V3{}; }
    const float f = std::fmin(most, kg * kCarryHz * s);
    return Mul(d, f / s);
}

}  // namespace cart
