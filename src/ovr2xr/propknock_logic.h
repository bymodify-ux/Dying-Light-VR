// propknock_logic.h - PX2 (Jay 2026-12-25: "throwing props or dropping them off a building should make some sort of noise"): when has a prop KNOCKED against
// something, read from its velocity alone. Pure; impact.cpp feeds it the velocities it already reads, tests/propknock_logic_test.cpp runs this.
//
// A contact takes speed away along the way the prop was going INTO the thing it met. So: the change of velocity that gravity does not explain (n = its way),
// and the speed the prop had against n. A throw, a kick or a blast adds speed along the way it goes: against n there is none, and it is silent.
// A prop in the hand changes its speed all the time without touching anything. There the hand is the measure: what stops the prop on a wall does not stop the
// hand, so the place in the hand goes on INTO the wall while the prop has stopped. When the hand itself stops, it is the other way round.
// The physics steps at 50 Hz, we read at 60-120 Hz: one step's gravity (0.2 m/s) may arrive in one update. It is far under the floors.
#pragma once
#include <cmath>
#include "impact_logic.h"   // V3

namespace knock {

namespace impact = ::dlvr::impact;
using impact::V3;

constexpr float kFreeMps = 1.0f, kFreeDv = 0.8f;    // a fall of 5 cm. Under it: resting, rocking, rolling on
constexpr float kHeldMps = 1.3f, kHeldDv = 0.9f;
constexpr float kHeldLead = 0.35f;                  // the hand goes on into it with at least this share of the speed
constexpr double kGapS = 0.12;                      // between two sounds of one prop
constexpr double kTakenS = 0.12, kLeftS = 0.03;     // just caught / just let go: the hand's own doing
constexpr double kCalmS = 0.5;                      // slower than kCalmMps for this long: the flight is over
constexpr float kCalmMps = 0.3f;

struct Hit { bool on = false; float mps = 0.0f; V3 n; };   // n = off the thing it met
struct State {
    double changed = -1e9, sounded = -1e9, calm = 0.0;
    bool held = false, known = false;
    int  bounces = 0;             // knocks since it was let go or last lay still
};

// was / is = its middle's velocity at the last update and now; want = how its place in the hand moves (held only).
inline Hit Step(State& s, V3 was, V3 is, float dt, bool held, V3 want, double now)
{
    Hit h;
    if (!s.known || s.held != held) { s.changed = s.known ? now : -1e9; s.known = true; s.held = held; s.bounces = 0; }
    if (impact::Len(is) > kCalmMps) { s.calm = 0.0; } else if (s.calm <= 0.0) { s.calm = now; } else if (now - s.calm >= kCalmS) { s.bounces = 0; }
    if (!(dt > 0.0f) || !impact::Finite(was) || !impact::Finite(is) || !impact::Finite(want) || now - s.changed < (held ? kTakenS : kLeftS)) { return h; }
    V3 dv = impact::Sub(is, was);
    if (!held) { dv.y += 9.81f * dt; }
    const float j = impact::Len(dv);
    if (!(j >= (held ? kHeldDv : kFreeDv))) { return h; }
    const V3 n = impact::Mul(dv, 1.0f / j);
    const float into = -impact::Dot(was, n);
    if (!(into >= (held ? kHeldMps : kFreeMps))) { return h; }
    if (held && !(-impact::Dot(impact::Sub(want, is), n) >= kHeldLead * into)) { return h; }
    h.on = true;
    h.mps = std::fmin(into, j);
    h.n = n;
    return h;
}
// May it sound now? Counts the bounce when it may.
inline bool MaySound(State& s, double now)
{
    if (now - s.sounded < kGapS) { return false; }
    s.sounded = now;
    ++s.bounces;
    return true;
}
// Each bounce quieter than its speed alone makes it; what is held in a hand is damped by it (and does not bounce: every knock is a new one).
inline float Vol(const State& s) { return s.held ? 0.7f : std::fmax(0.35f, std::pow(0.8f, static_cast<float>(s.bounces > 0 ? s.bounces - 1 : 0))); }

// ---- what the enemies hear: ONE noise a flight, at its hardest contact ----
// Which contact is the hardest is known only afterwards: the loudest so far waits kWaitS for a louder one. After it is told, only one kLouder times as far
// (a ledge first, then the street) is told too, and the bounces never are.
constexpr double kWaitS = 0.35, kHeldAgainS = 2.0;
constexpr float kLouder = 1.3f;
struct Loud { float best = 0.0f, told = 0.0f; V3 at; bool large = false; double bestAt = 0.0, toldAt = -1e9; };
inline void NewFlight(Loud& l) { l.told = 0.0f; }
inline void Heard(Loud& l, float radiusM, V3 at, bool large, double now)
{
    if (!(radiusM > 0.5f) || !(radiusM > l.best) || !(radiusM > kLouder * l.told)) { return; }
    l.best = radiusM;
    l.at = at;
    l.large = large;
    l.bestAt = now;
}
inline bool Due(const Loud& l, double now) { return l.best > 0.0f && now - l.bestAt >= kWaitS; }
inline void Told(Loud& l, double now) { l.told = l.best; l.best = 0.0f; l.toldAt = now; }

// DESTROYABLE_LARGE (heard far, on the enemies' radar) is for the heavy things that come down from a height; all else is the small one.
constexpr float kLargeKg = 10.0f, kLargeFallM = 3.0f, kLargeMps = 7.0f;
inline bool IsLarge(float kg, float fallM, float mps) { return kg >= kLargeKg && fallM >= kLargeFallM && mps >= kLargeMps; }
constexpr float kSmallMaxM = 10.0f;   // the small noise's own radius in the game

}  // namespace knock
