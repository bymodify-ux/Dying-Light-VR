// weaponcut_logic.h - W2 + S2: ONE CONTACT, ONE RESULT (plan 2026-12-15-one-sword-one-rifle-one-hold.md). Engine-free.
// A held weapon's touch on a body is judged once, where it touches: the speed of THAT point of the weapon into the surface, the mass behind
// it there, and what leads (physdmg's shape profile):
//   under kTouchMps        only a touch: no damage
//   an edge, leading       a cut: its energy buys depth (kCutJPerM2 x the edge in the flesh x the way). Enough for the whole limb: it goes
//                          through, slowed. Not enough: it stops where the energy ends
//   a flat, a spine, a shaft, a head    blunt: it stops at the surface
//   a point                tip_logic.h decides; the blade then sits in the body (stabstick.cpp)
//   a head (an axe, a pick; L2)   the swing drives it in, across the shaft: Enter() - it sticks, it never slides through like a thrust
// Tests: tests/weaponcut_logic_test.cpp.
#pragma once
#include <cmath>
#include "physdmg_logic.h"
#include "tip_logic.h"

namespace wcut {

constexpr float kTouchMps = 1.0f;       // below: contact only
constexpr float kNearEdgeM = 0.08f;     // the touching point this near the rim: the edge is what touches
constexpr float kGuardM = 0.10f;        // this near the palm along the shaft it is the guard or the grip: never an edge
constexpr float kFaceMin = 0.25f;       // the rim must face the surface at least this much (cos)
constexpr float kAlignMin = 0.5f;       // and the motion must lead with it (physdmg's own line between edge and flat)
// Energy to open flesh and bone, per area cut. 5800 J/m2: a 1.15 kg blow at 8 m/s (37 J, physdmg's reference hit) just passes an 8 cm limb;
// in a chest (a 20 cm wide cut) the same blow goes 3 cm deep.
constexpr float kCutJPerM2 = 5800.0f;
constexpr float kStallMps = 0.3f;       // slower than this in the flesh: it has stopped
constexpr float kSitsM = 0.04f;         // an edge stopped this deep is stuck: it needs a pull

enum class Kind : int { Touch = 0, Blunt = 1, Cut = 2, Pierce = 3 };
inline const char* KindName(Kind k) { return k == Kind::Pierce ? "PIERCE" : k == Kind::Cut ? "CUT" : k == Kind::Blunt ? "BLUNT" : "touch"; }

struct In {
    const physdmg::Profile* prof;   // may be null: blunt, kg behind it
    float p[3];                     // the touching point, Holder frame (the palm is at its origin)
    float v[3];                     // that point's velocity by the hand, Holder frame
    float n[3];                     // the body's surface normal (out of the body), Holder frame, unit
    float kg;                       // the weapon's real weight (no profile)
    float r;                        // the touched limb's radius (m)
};
struct Out {
    Kind  kind;
    int   feat;                     // the profile's leading feature (-1 = none)
    float into, speed, align, mEff, energy;
    float edgeM;                    // the edge that is in the flesh
    float needJ;                    // to go through the limb
    float depthM;                   // what the energy buys (Cut), at most the limb
    bool  through;
    physdmg::Strike st;             // for the damage
};

// the rim of an edge feature: along the shaft, less its facing
inline void Rim(const physdmg::Profile& pr, const physdmg::Feat& f, float d[3])
{
    const float s = physdmg::Dot(pr.shaft, f.n);
    float t[3] = { pr.shaft[0] - s * f.n[0], pr.shaft[1] - s * f.n[1], pr.shaft[2] - s * f.n[2] };
    physdmg::Unit(t, d);
}
inline float RimDist(const physdmg::Profile& pr, const physdmg::Feat& f, const float p[3])
{
    float d[3], e[3] = { p[0] - f.p[0], p[1] - f.p[1], p[2] - f.p[2] };
    Rim(pr, f, d);
    float t = physdmg::Dot(e, d);
    t = t > f.half ? f.half : t < -f.half ? -f.half : t;
    for (int k = 0; k < 3; ++k) { e[k] -= d[k] * t; }
    return physdmg::Len(e);
}

inline Out Judge(const In& in, physdmg::StrikeCfg c)
{
    Out o{};
    o.kind = Kind::Touch;
    o.feat = -1;
    o.speed = physdmg::Len(in.v);
    o.into = -physdmg::Dot(in.v, in.n);
    if (!std::isfinite(o.speed) || !std::isfinite(o.into)) { o.speed = o.into = 0.0f; return o; }
    const float dist = physdmg::Len(in.p);
    o.mEff = in.prof ? physdmg::EffMass(*in.prof, 0.0f, dist, c.armKg) : 0.4f * in.kg + c.armKg;
    o.align = 1.0f;
    int type = physdmg::kBlunt;
    if (in.prof && o.speed > 1.0e-3f) {
        const physdmg::Profile& pr = *in.prof;
        float best = -1.0f;
        const bool guard = std::fabs(physdmg::Dot(in.p, pr.shaft)) < kGuardM;
        for (int i = 0; i < pr.n && !guard; ++i) {
            const physdmg::Feat& f = pr.f[i];
            if (f.type != physdmg::kEdge || RimDist(pr, f, in.p) > kNearEdgeM || -physdmg::Dot(f.n, in.n) < kFaceMin) { continue; }
            const float al = physdmg::Dot(in.v, f.n) / o.speed;
            if (al > best) { best = al; o.feat = i; }
        }
        if (o.feat >= 0 && best >= kAlignMin) { type = physdmg::kEdge; o.align = best; }
        else {   // the flat, a spine, a face or the shaft: the nearest part that is not an edge names it
            float near_ = 1.0e9f;
            o.feat = -1;
            for (int i = 0; i < pr.n; ++i) {
                const physdmg::Feat& f = pr.f[i];
                if (f.type == physdmg::kEdge || f.type == physdmg::kPoint) { continue; }
                const float q = RimDist(pr, f, in.p);
                if (q < near_) { near_ = q; o.feat = i; }
            }
            if (o.feat >= 0 && pr.f[o.feat].type == physdmg::kHandle) { type = physdmg::kHandle; }
        }
    }
    c.minSpeed = kTouchMps;
    o.st.feat = o.feat;
    o.st.type = type;
    o.st.speed = o.st.into = o.into;   // what goes into the body counts, not what slides along it
    o.st.align = o.align;
    o.st.mEff = o.mEff;
    physdmg::Score(o.st, c);
    o.energy = o.into > 0.0f ? o.st.energy : 0.0f;
    if (o.into < kTouchMps) { o.st.damage = 0.0f; return o; }
    o.kind = type == physdmg::kEdge ? Kind::Cut : Kind::Blunt;
    if (o.kind == Kind::Cut) {
        const float r = in.r > 0.02f ? in.r : 0.02f, whole = 2.0f * r;
        const float edge = 2.0f * in.prof->f[o.feat].half;
        o.edgeM = std::fmin(edge, whole);
        if (o.edgeM < 0.03f) { o.edgeM = 0.03f; }
        o.needJ = kCutJPerM2 * o.edgeM * whole;
        o.depthM = std::fmin(whole, o.energy / (kCutJPerM2 * o.edgeM));
        o.through = o.energy >= o.needJ;
    }
    return o;
}

// HIT1: a contact is judged once, at the first update the weapon touches AND its speed is known. Met with an unknown speed it waits: zero is no speed.
struct Once {
    bool judged;
    unsigned long long at, judgedAt;
};
inline bool JudgeNow(Once& o, bool touching, bool known, unsigned long long now)
{
    if (o.judged || !touching || !known) { return false; }
    o.judged = true;
    o.judgedAt = now;
    return true;
}

// HIT2 (log only): a second blow inside one contact. The touching point moved out or stood nearly still with the hand back at the surface, then it comes
// in again at blow speed while it touches. A blade that rests, leans or is pulled out never does; nor does a hand that shakes far beyond the body.
constexpr float kStillMps = 0.5f, kStrokeMps = 2.5f, kBackAtM = 0.15f;
constexpr unsigned long long kStrokeMs = 60;   // the first blow's own way in is over
struct Again { bool armed; unsigned n; };
// into = the hand's speed at that point into the surface; behindM = how far the weapon is held back; inFlesh = the blade is in it
inline bool NewStroke(Again& a, const Once& o, bool known, bool touching, bool inFlesh, float into, float behindM, unsigned long long now)
{
    if (!o.judged || !known || inFlesh || now - o.judgedAt < kStrokeMs) { return false; }
    if (into < kStillMps) { a.armed = a.armed || behindM < kBackAtM; return false; }
    if (!a.armed || !touching || into < kStrokeMps) { return false; }
    a.armed = false;
    ++a.n;
    return true;
}

// ---- the blade in the flesh ----
// It goes in at the speed it came with and the cut takes its energy: v^2 = 2 E / m. let = how deep it may be now.
struct Bite {
    bool  on, through, stopped;
    float e, m, edgeM, whole;
    float let;
    float cap;                  // > 0: a head goes no deeper than it stands out from its shaft; then the haft stops it
};
inline void BiteStart(Bite& b, const Out& o, float r)
{
    b = Bite{};
    if (o.kind != Kind::Cut) { return; }
    b.on = true;
    b.e = o.energy; b.m = o.mEff; b.edgeM = o.edgeM;
    b.whole = 2.0f * (r > 0.02f ? r : 0.02f);
}
inline float BiteMps(const Bite& b) { return b.on && b.e > 0.0f && b.m > 0.0f ? std::sqrt(2.0f * b.e / b.m) : 0.0f; }
// The next limb on its way: what is left of the energy goes on there.
inline void BiteNext(Bite& b, float edge, float r)
{
    b.whole = 2.0f * (r > 0.02f ? r : 0.02f);
    b.edgeM = std::fmax(0.03f, std::fmin(edge, b.whole));
    b.let = 0.0f;
    b.through = b.stopped = false;
}
inline void BiteStep(Bite& b, float dt)
{
    if (!b.on || b.through || b.stopped) { return; }
    const float res = kCutJPerM2 * b.edgeM;
    float left = dt > 0.0f ? (dt < 0.05f ? dt : 0.05f) : 0.0f;
    while (left > 0.0f) {                                    // small steps: the speed falls on the way
        const float h = left < 0.002f ? left : 0.002f;
        left -= h;
        const float v = BiteMps(b);
        if (v < kStallMps) { b.stopped = true; b.e = 0.0f; return; }
        const float d = v * h;
        b.let += d;
        b.e -= res * d;
        if (b.e < 0.0f) { b.e = 0.0f; }
        if (b.cap > 0.0f && b.cap < b.whole && b.let >= b.cap) { b.let = b.cap; b.e = 0.0f; b.stopped = true; return; }
        if (b.let >= b.whole) { b.let = b.whole; b.through = true; return; }
    }
}
// How far the solver may let the weapon into this limb. Its depth there is the way OUT, so it never reads more than the radius: past the
// middle the surface pushes it on. A blade that has not paid for the whole limb is held short of the middle, by more than the solver's step.
inline float BiteAllow(const Bite& b, float maxPen)
{
    if (!b.on) { return 0.0f; }
    return b.through ? maxPen + 0.02f : std::fmin(b.let, std::fmax(0.0f, maxPen - 0.02f));
}

// ---- L2: may this tip go in? ----
// A BLADE (kind 0, 2) goes in by a thrust: along its own line, whatever its edge. Test 45 let a swing that was 55 deg off its line through
// the body as "a thrust". A HEAD (kind 1) goes in by the swing: an edge as deep as its energy cuts, a point as the tip model says, and
// neither deeper than it stands out from the shaft.
constexpr float kThrustDeg = 35.0f, kChopDeg = 55.0f, kPickDeg = 45.0f;
constexpr float kChopMps = 3.0f;        // a head let fall on a body does not stick in it
struct Enter_ { bool on, chop; float depth, mps, cosA, angleDeg; };
inline Enter_ Enter(const tip::TipRow& r, const float vel[3], const float axis[3], float kg, float edgeM)
{
    Enter_ o{};
    tip::In in{};
    for (int k = 0; k < 3; ++k) { in.vel[k] = vel[k]; in.axis[k] = axis[k]; }
    in.massKg = kg;
    tip::Tip t = tip::TipOf(r);
    o.chop = r.kind == 1;
    t.edge = o.chop;                                         // the tip model's wide angle is for what is swung in only
    const tip::Out to = tip::Decide(t, in);
    o.mps = to.alongMps;
    o.angleDeg = to.angleDeg;
    o.cosA = std::cos(to.angleDeg * 0.01745329f);
    if (to.v != tip::Verdict::Pierce || to.angleDeg > (!o.chop ? kThrustDeg : r.edge ? kChopDeg : kPickDeg)) { return o; }
    o.depth = to.depthM;
    if (o.chop) {
        if (to.alongMps < kChopMps) { return o; }
        if (r.edge) { o.depth = std::fmin(r.depth, to.energyJ / (kCutJPerM2 * std::fmax(0.03f, std::fmin(0.15f, edgeM)))); }
        if (o.depth < std::fmin(kSitsM, 0.8f * r.depth)) { return o; }
    }
    o.on = true;
    return o;
}

// ---- depth along the blade ----
// How far back along the blade from its tip the surface of a capsule (a b r) lies: 0 = the tip is outside. axis = the way the tip points, unit.
inline float AlongIn(const float tip[3], const float axis[3], const float a[3], const float b[3], float r)
{
    auto out = [&](float s) {
        float ab[3], ap[3], d[3];
        for (int k = 0; k < 3; ++k) { ab[k] = b[k] - a[k]; ap[k] = tip[k] - axis[k] * s - a[k]; }
        const float l2 = physdmg::Dot(ab, ab);
        float t = l2 > 1.0e-10f ? physdmg::Dot(ap, ab) / l2 : 0.0f;
        t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
        for (int k = 0; k < 3; ++k) { d[k] = ap[k] - ab[k] * t; }
        return physdmg::Len(d) - r;
    };
    if (out(0.0f) >= 0.0f) { return 0.0f; }
    float s = 0.0f;
    for (int i = 0; i < 64 && s < 2.0f; ++i) {               // sphere tracing from the inside: the way out is never shorter than that
        const float o = out(s);
        if (o >= -0.0005f) { break; }
        s += std::fmax(0.0005f, -o);
    }
    return s;
}

}  // namespace wcut
