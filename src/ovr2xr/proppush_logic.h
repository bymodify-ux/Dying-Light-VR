// proppush_logic.h - G5: what moves a big crate that no hand can lift: a blast, the player running into it, two palms that push (plan
// 2026-12-15-one-sword-one-rifle-one-hold.md, g5-physics). Pure; heavyprop.cpp feeds it, tests/proppush_logic_test.cpp runs it.
//
// THE PHYSICS STEPS AT 50 Hz: a force given once acts for 0.02 s. So an impulse J is the force J / 0.02, once; and a steady force F, given anew at every
// update of ours (dt apart), is F x dt / 0.02 - without that, hands at 90 Hz push 1.8 times as hard as they are told to.
#pragma once
#include <cstdint>

#include "heavyprop_logic.h"

namespace push {

using heavy::V3; using heavy::Sub; using heavy::Mul; using heavy::Dot; using heavy::Len; using heavy::Norm;

constexpr float kStepS = 0.02f;
inline float ForceOf(float impulse) { return impulse / kStepS; }
inline float Steady(float forceN, float dt) { return forceN * std::fmax(0.0f, std::fmin(dt, 0.05f)) / kStepS; }

// ---- a blast ----
// J0 = the old push at that distance (propphys::BlastWakeImpulse). It did not know how big the prop is; a pressure wave pushes on the side that faces it.
// 1.75 a square metre makes 86 kg of crate (1.5 m2) 2 m from a red barrel move off at 3 m/s.
constexpr float kPerM2 = 1.75f, kOldStepS = 0.011f, kOldMaxN = 9000.0f, kMaxMps = 12.0f;
inline float FacingM2(const float mn[3], const float mx[3], V3 dir)
{
    const float x = mx[0] - mn[0], y = mx[1] - mn[1], z = mx[2] - mn[2];
    return std::fabs(dir.x) * y * z + std::fabs(dir.y) * x * z + std::fabs(dir.z) * x * y;
}
// The impulse. A small prop never gets more than it really got before (that force was J0 / 0.011 s, 9000 N at most, for a 0.02 s step).
inline float Blast(float J0, float m2, float kg)
{
    if (!(J0 > 0.0f) || !(m2 > 0.0f) || !(kg > 0.0f)) { return 0.0f; }
    const float was = std::fmin(J0 / kOldStepS, kOldMaxN) * kStepS, J = J0 * kPerM2 * m2;
    return std::fmin(m2 < 1.0f ? std::fmin(J, was) : J, kg * kMaxMps);
}
// Only what is missing: the engine pushes loose props itself. vOut = how fast it already leaves the blast.
inline float Missing(float J, float kg, float vOut) { return std::fmax(0.0f, J - kg * std::fmax(0.0f, vOut)); }

// ---- the player runs into it ----
constexpr float kPlayerKg = 80.0f, kPlayerR = 0.35f, kPlayerM = 1.75f;
constexpr float kRunMps = 4.0f;             // toward the prop: a walk (about 2.5 m/s) does not knock it
constexpr float kNotRunMps = 12.0f;         // a fall, a car, a teleport
constexpr float kTouchM = 0.12f, kAwayM = 0.45f;
constexpr uint64_t kAgainMs = 700;
struct Meet { bool on = false; float gap = 1e9f; V3 dir, at; };   // dir = level, from the player into the prop; at = the middle of its height there
inline Meet MeetBox(V3 feet, const float mn[3], const float mx[3])
{
    Meet m;
    // something a person steps over, or that hangs over the head, is not run into
    if (mx[1] < feet.y + 0.35f || mn[1] > feet.y + kPlayerM - 0.25f) { return m; }
    const float x = std::fmin(std::fmax(feet.x, mn[0]), mx[0]), z = std::fmin(std::fmax(feet.z, mn[2]), mx[2]);
    V3 d = { x - feet.x, 0.0f, z - feet.z };
    float l = Len(d);
    m.gap = l - kPlayerR;
    if (l < 1e-3f) { d = { 0.5f * (mn[0] + mx[0]) - feet.x, 0.0f, 0.5f * (mn[2] + mx[2]) - feet.z }; l = Len(d); }
    if (l < 1e-3f) { return m; }
    m.on = true;
    m.dir = Mul(d, 1.0f / l);
    m.at = { x, 0.5f * (mn[1] + mx[1]), z };
    return m;
}
// The same against the prop as it is turned (W, I = its transform and the inverse, 3x4 rows; lmn, lmx = its own box): a crate that stands askew has a
// world box 40 % too wide, and would be hit a step before the player is there.
inline Meet MeetTurned(V3 feet, const float W[12], const float I[12], const float lmn[3], const float lmx[3], const float wmn[3], const float wmx[3])
{
    Meet m = MeetBox(feet, wmn, wmx);
    if (!m.on) { return m; }
    const auto thr = [](const float M[12], V3 p) {
        return V3{ M[0] * p.x + M[1] * p.y + M[2] * p.z + M[3], M[4] * p.x + M[5] * p.y + M[6] * p.z + M[7], M[8] * p.x + M[9] * p.y + M[10] * p.z + M[11] };
    };
    const V3 l = thr(I, { feet.x, m.at.y, feet.z });
    const V3 q = thr(W, { std::fmin(std::fmax(l.x, lmn[0]), lmx[0]), std::fmin(std::fmax(l.y, lmn[1]), lmx[1]), std::fmin(std::fmax(l.z, lmn[2]), lmx[2]) });
    const V3 d = { q.x - feet.x, 0.0f, q.z - feet.z };
    const float g = Len(d);
    m.gap = g - kPlayerR;
    if (g > 1e-3f) { m.dir = Mul(d, 1.0f / g); m.at = { q.x, m.at.y, q.z }; }
    return m;
}
// Two masses meeting, no bounce. vProp = how fast it already goes that way.
inline float Run(float vPlayer, float vProp, float kg)
{
    const float v = vPlayer - std::fmax(0.0f, vProp);
    if (!(kg > 0.0f) || !(vPlayer >= kRunMps) || vPlayer > kNotRunMps || !(v > 0.0f)) { return 0.0f; }
    return kPlayerKg * kg / (kPlayerKg + kg) * v;
}
// One blow a contact: the next only after the player has been away from it.
struct Once { const void* obj = nullptr; uint64_t at = 0; bool away = true; };
inline bool MayHit(Once& o, const void* obj, float gap, uint64_t now)
{
    if (o.obj != obj) { o = Once{}; o.obj = obj; }
    if (gap > kAwayM) { o.away = true; }
    return o.away && now - o.at >= kAgainMs && gap <= kTouchM;
}
inline void Hit(Once& o, uint64_t now) { o.at = now; o.away = false; }

// The player's speed over the last tenth of a second: the engine has stopped the player before we see the contact.
struct Going {
    static constexpr int kN = 6;
    V3 pos, vel[kN];
    double at = 0.0;
    int n = 0;
};
inline void Step(Going& g, V3 pos, double t)
{
    const double dt = t - g.at;
    if (g.at > 0.0 && dt < 0.018) { return; }
    const V3 v = dt > 0.0 ? Mul(Sub(pos, g.pos), static_cast<float>(1.0 / dt)) : V3{};
    if (g.at <= 0.0 || dt > 0.25 || Len(v) > 40.0f) { g.n = 0; } else {
        for (int i = Going::kN - 1; i > 0; --i) { g.vel[i] = g.vel[i - 1]; }
        g.vel[0] = v;
        if (g.n < Going::kN) { ++g.n; }
    }
    g.pos = pos;
    g.at = t;
}
// the speed along dir: the second fastest of the samples, so one bad reading is no run
inline float Toward(const Going& g, V3 dir)
{
    float a = 0.0f, b = 0.0f;
    for (int i = 0; i < g.n; ++i) { const float v = Dot({ g.vel[i].x, 0.0f, g.vel[i].z }, dir); if (v > a) { b = a; a = v; } else if (v > b) { b = v; } }
    return b;
}

// ---- the palms ----
constexpr float kHandN = 300.0f;            // one hand; friction under 86 kg is about 420 N: it takes two
constexpr float kPalmNPerM = 3000.0f;       // how far the real hand is in it -> how hard it pushes
constexpr uint64_t kLeanMs = 250;           // a frozen one is freed by hands that lean on it this long with
constexpr float kLeanN = 200.0f;            // ... at least this much
struct Lean { const void* obj = nullptr; uint64_t since = 0; };
inline bool LeansOn(Lean& l, const void* obj, float forceN, uint64_t now)
{
    if (!obj || forceN < kLeanN) { l = Lean{}; return false; }
    if (l.obj != obj) { l.obj = obj; l.since = now; }
    return now - l.since >= kLeanMs;
}

}  // namespace push
