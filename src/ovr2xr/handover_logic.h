// handover_logic.h - WEAPONS P2 items 2 and 3, the pure half (unit-tested: src/tests/handover_logic_test.cpp).
//
// ITEM 2 - EITHER HAND KEEPS A TWO-HANDED HOLD (Jay, test 30): "hold ANY weapon with two hands, let go with one, the other still holds it;
// the weapon dangles by its weight from the still-attached hand's hold point, and regrips." Example: right on the shotgun's trigger, left
// on the pump; the right lets go (to take a grenade) - the left still holds the shotgun by the pump; the right regrips the trigger.
//   - Carrier: which hand the GAME has the item in (0 right / 1 left). Support: the other hand, gripping the same weapon.
//   - CarrierStep decides, per update, from the two grips: the carrier letting go while the support holds = HAND OVER (the support becomes
//     the carrier - the side effects ask the game to move the item to that hand; nothing is dropped); a hand closing on the hanging weapon =
//     REGRIP (it becomes the support; the carrier stays); the last hand letting go = RELEASE (today's let-go: drop / holster / throw).
//   - HangStep swings the weapon about the hand that holds it: a rigid body pinned at the hold point (s along the shaft), driven by gravity
//     and by the hand's own acceleration, damped by the grip (friction from the inventory's GrabAt). Mass, balance point and inertia come
//     from the weaponphys Body, so a sledge hangs heavy and slow, a knife barely moves.
// ITEM 3 - ONE-HANDED SHOTGUN PUMP (Jay): with only the pump hand on a shotgun, a flick (the gun's weight against the hand) racks it.
//   - FlickStep watches the pump hand's acceleration along the bore: a hard shove FORWARD then BACK (or back then forward) within a short
//     window throws the heavy receiver against the pump - one rack. Its peak speed along the bore is logged with each pump.
// No Windows, no logging, no globals, no allocation.
#pragma once

#include <cmath>

namespace dlvr {
namespace handover {

// ---------------------------------------------------------------------------------------------------------------- item 2: who carries
enum class Act : int {
    None = 0,       // nothing changes
    HandOver,       // the carrier let go, the support holds: the support hand becomes the carrier (move the item in the game, no drop)
    Regrip,         // a free hand closed on the weapon: it becomes the support (two hands again)
    SupportLetGo,   // the support let go; the carrier still holds - today's one-handed hold
    Release,        // the last hand let go: today's let-go (drop / holster / throw) belongs to the carrier
};
inline const char* ActName(Act a)
{
    switch (a) {
        case Act::HandOver:     return "HAND OVER";
        case Act::Regrip:       return "REGRIP";
        case Act::SupportLetGo: return "SUPPORT LET GO";
        case Act::Release:      return "RELEASE";
        default:                return "none";
    }
}

struct Carry {
    int carrier = -1;          // 0 right, 1 left, -1 = no weapon held
    bool grip[2] = {};         // each hand closed ON THIS WEAPON (the support's grip zone / the carrier's hold)
    bool hanging = false;      // held by one hand after a hand-over or a carrier let-go (it swings - HangStep)
    int handOvers = 0;         // this weapon's hand-overs (for the log)
    int pendingFrom = -1;      // a hand-over asked of the game, not seen yet: the hand it comes FROM (-1 = none)
    int pendingUpdates = 0;    // updates waited; after kPendingMax the hand-over is given up (the game refused it)
};
constexpr int kPendingMax = 90;   // ~1.5 s at 60 updates/s

// One update. carrier = the hand the game has the item in now (-1 none); gripNow[h] = hand h's grip is closed on this weapon (for the
// carrier: its grip is down; for the other hand: it is in the weapon's grab zone - twohand's zone - with its grip down).
// handOverOk = the game can move the item to the other hand now (a bridge, see the plan); false = a carrier let-go is a Release.
inline Act CarrierStep(Carry& c, int carrier, const bool gripNow[2], bool handOverOk)
{
    if (c.pendingFrom >= 0) {             // waiting for the game to move the item
        if (carrier == c.carrier) {
            c.pendingFrom = -1;           // moved: carry on from here
        } else if (carrier == c.pendingFrom && ++c.pendingUpdates <= kPendingMax) {
            c.grip[0] = gripNow[0];
            c.grip[1] = gripNow[1];
            return Act::None;
        } else {
            c.pendingFrom = -1;           // refused / timed out / another item: start again below
        }
    }
    if (carrier != 0 && carrier != 1) { c = Carry{}; return Act::None; }
    if (c.carrier != carrier) {           // a new weapon, or the game moved it: start from its grips now
        const int ho = c.carrier >= 0 ? c.handOvers : 0;
        c = Carry{};
        c.carrier = carrier;
        c.grip[0] = gripNow[0];
        c.grip[1] = gripNow[1];
        c.handOvers = ho;
        return Act::None;
    }
    const int s = 1 - carrier;
    const bool cWas = c.grip[carrier], sWas = c.grip[s];
    const bool cNow = gripNow[carrier], sNow = gripNow[s];
    c.grip[0] = gripNow[0];
    c.grip[1] = gripNow[1];
    if (cWas && !cNow) {
        if (sNow && handOverOk) {         // the carrier opened, the support holds on: hand it over
            c.pendingFrom = carrier;
            c.pendingUpdates = 0;
            c.carrier = s;
            c.grip[carrier] = false;
            c.hanging = true;
            ++c.handOvers;
            return Act::HandOver;
        }
        c.hanging = false;
        return Act::Release;              // no support grip, or no hand-over possible: today's let-go
    }
    if (!cNow) { return Act::None; }      // the carrier is not holding (between draws) - nothing to decide
    if (!sWas && sNow) { c.hanging = false; return Act::Regrip; }
    if (sWas && !sNow) { c.hanging = true; return Act::SupportLetGo; }
    return Act::None;
}

// ---------------------------------------------------------------------------------------------------------------- item 2: the hang
// The weapon pinned at its hold point, swinging. State: u = the unit vector from the hold point along the shaft toward the balance point's
// side (world), w = angular velocity (rad/s, world). The pivot is the hand; the hand's own acceleration a (m/s^2, world) acts like gravity
// reversed on the weapon. Physical constants per weapon: d = |comS - sHold| (m), I = the inertia about the hold point perpendicular to the
// shaft (InertiaAbout, kg m^2), m (kg). damp = 1/s from the grip: a firm high-friction grip damps hard (the weapon follows the hand), a
// loose one lets it swing. The shaft's own roll is not modelled (the hand holds it).
struct Hang {
    float u[3] = { 0.0f, 0.0f, -1.0f };
    float w[3] = { 0.0f, 0.0f, 0.0f };
};
struct HangBody {
    float massKg = 0.0f;
    float dM = 0.0f;           // hold point -> balance point along the shaft (m, >= 0)
    float iHold = 0.0f;        // inertia about the hold point (kg m^2)
    float damp = 6.0f;         // 1/s
};
// The grip's damping from the inventory's grip friction (0..1) and whether the hand holds the natural grip: 3/s on bare steel up to
// 14/s on a rubber grip held where it is meant to be held.
inline float GripDamping(float friction01, bool natural)
{
    const float f = friction01 < 0.0f ? 0.0f : (friction01 > 1.0f ? 1.0f : friction01);
    return 3.0f + 11.0f * f * (natural ? 1.0f : 0.7f);
}

inline void Cross(const float a[3], const float b[3], float o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}
inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// One step of dt seconds. g = gravity (m/s^2, world, e.g. 0 0 -9.81); handAcc = the hold hand's acceleration (world). Returns false (state
// untouched) on a degenerate body or non-finite input. Torque about the pivot: tau = (d u) x m (g - a); w' = tau / I - damp w; the
// component of w along u is removed (no roll); u turns by w over dt and is renormalised.
inline bool HangStep(Hang& h, const HangBody& b, const float g[3], const float handAcc[3], float dt)
{
    if (!(b.massKg > 0.0f) || !(b.iHold > 1e-6f) || !(dt > 0.0f) || dt > 0.1f || !std::isfinite(b.dM) || b.dM < 0.0f) { return false; }
    for (int i = 0; i < 3; ++i) {
        if (!std::isfinite(g[i]) || !std::isfinite(handAcc[i]) || !std::isfinite(h.u[i]) || !std::isfinite(h.w[i])) { return false; }
    }
    const float geff[3] = { g[0] - handAcc[0], g[1] - handAcc[1], g[2] - handAcc[2] };
    const float r[3] = { b.dM * h.u[0], b.dM * h.u[1], b.dM * h.u[2] };
    float tau[3];
    Cross(r, geff, tau);
    for (int i = 0; i < 3; ++i) { tau[i] *= b.massKg; }
    const float k = std::exp(-b.damp * dt);
    for (int i = 0; i < 3; ++i) { h.w[i] = h.w[i] * k + tau[i] / b.iHold * dt; }
    const float along = Dot(h.w, h.u);
    for (int i = 0; i < 3; ++i) { h.w[i] -= along * h.u[i]; }
    float du[3];
    Cross(h.w, h.u, du);
    float l = 0.0f;
    for (int i = 0; i < 3; ++i) { h.u[i] += du[i] * dt; l += h.u[i] * h.u[i]; }
    l = std::sqrt(l);
    if (!(l > 1e-6f)) { return false; }
    for (int i = 0; i < 3; ++i) { h.u[i] /= l; }
    return true;
}

// ---------------------------------------------------------------------------------------------------------------- item 3: the flick
// The pump hand's velocity along the gun's bore (m/s, + toward the muzzle), sampled each update. A rack = the velocity swinging from at
// least +vMin to at least -vMin (or the reverse) within windowS: the hand shoved the pump one way and the receiver's inertia carried the
// gun the other. One rack per swing; a new one needs the velocity back under vMin/2 first (the hand settles).
struct Flick {
    float peakFwd = 0.0f, peakBack = 0.0f;   // the largest +v / -v seen in the open window (m/s, both >= 0)
    float tFwd = -1.0f, tBack = -1.0f;       // when each was seen (s); -1 = not in the window
    bool armed = true;                       // false after a rack until the hand settles
    int racks = 0;
};
struct FlickHit {
    bool rack = false;
    float speed = 0.0f;   // the swing's size: peakFwd + peakBack (m/s)
    bool fwdFirst = false;
};
inline FlickHit FlickStep(Flick& f, float vAlongBore, float t, float vMin = 0.8f, float windowS = 0.35f)
{
    FlickHit out;
    if (!std::isfinite(vAlongBore) || !std::isfinite(t)) { return out; }
    if (!f.armed) {
        if (std::fabs(vAlongBore) < 0.5f * vMin) { f.armed = true; f.peakFwd = f.peakBack = 0.0f; f.tFwd = f.tBack = -1.0f; }
        return out;
    }
    if (f.tFwd >= 0.0f && t - f.tFwd > windowS) { f.peakFwd = 0.0f; f.tFwd = -1.0f; }
    if (f.tBack >= 0.0f && t - f.tBack > windowS) { f.peakBack = 0.0f; f.tBack = -1.0f; }
    if (vAlongBore >= vMin && vAlongBore > f.peakFwd) { f.peakFwd = vAlongBore; f.tFwd = t; }
    if (-vAlongBore >= vMin && -vAlongBore > f.peakBack) { f.peakBack = -vAlongBore; f.tBack = t; }
    if (f.tFwd >= 0.0f && f.tBack >= 0.0f) {
        out.rack = true;
        out.speed = f.peakFwd + f.peakBack;
        out.fwdFirst = f.tFwd < f.tBack;
        ++f.racks;
        f.armed = false;
    }
    return out;
}

}  // namespace handover
}  // namespace dlvr
