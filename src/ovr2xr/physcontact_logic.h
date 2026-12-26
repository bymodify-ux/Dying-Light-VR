// physcontact_logic.h - P2: props against BODIES (actors and the player). Pure; tests: src/tests/physcontact_logic_test.cpp.
//
// Jay (test 30): "drop a bucket on a zombie's head; it stays there until it slides off ... zombies walking into a crate must move it ...
// walking into a chair sends it flying, a 60 kg crate barely moves". Nobody knows yet whether the engine collides props with LIVING
// actors at all (standing enemies have no ragdoll - only the 14 tracked handcoll shapes). So P2 starts with the measurement:
//   ActorWatch - from the moment a prop comes within reach of an actor's shape, ~0.6 s of samples: how deep the prop's centre got,
//                its motion relative to the shape, and a verdict (Classify).
//   PushCap    - the player's body: the speed a walking person can give a prop of this mass (momentum + push strength vs friction);
//                impact.cpp logs every body push and only ever takes away the excess.
#pragma once
#include <cmath>
#include "impact_logic.h"   // impact::V3

namespace physcontact {

namespace impact = ::dlvr::impact;

using impact::V3;

// The point of segment a-b nearest p.
inline V3 Closest(V3 p, V3 a, V3 b)
{
    const V3 ab = impact::Sub(b, a);
    const float l2 = impact::Dot(ab, ab);
    float t = l2 > 1e-9f ? impact::Dot(impact::Sub(p, a), ab) / l2 : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    return impact::Add(a, impact::Mul(ab, t));
}

// A prop's reach as a ball: impact.cpp's rule (0.10 m + 0.04 x cbrt(kg)): a 1.5 kg bucket 0.146 m, a 60 kg crate 0.256 m.
inline float PropReach(float kg) { return 0.10f + 0.04f * std::cbrt(kg > 0.0f ? kg : 0.0f); }

// ---- the actor contact watch ----
enum class Verdict { None, PassesThrough, Rides, PushedByActor, Collides };
inline const char* VerdictName(Verdict v)
{
    return v == Verdict::PassesThrough ? "PASSES THROUGH - the engine does not collide this prop with the living actor"
         : v == Verdict::Rides         ? "RIDES - it stays on the actor and moves with it"
         : v == Verdict::PushedByActor ? "PUSHED BY THE ACTOR - its shape drove the prop away"
         : v == Verdict::Collides      ? "COLLIDES - stopped / bounced at the actor's surface"
                                       : "none";
}

constexpr float kWatchEnterM = 0.03f;   // a watch starts when the prop's ball is this close to a shape's surface
constexpr float kWatchLeaveM = 0.25f;   // ... and ends this far apart again
constexpr int   kWatchTicks = 40;       // or after this many ticks (~0.6 s at 60 Hz)

struct ActorWatch {
    bool on = false;
    int ticks = 0, contactTicks = 0;
    float propR = 0.0f;
    float startGap = 0.0f, minGap = 1e9f;      // gap = the prop CENTRE's distance to the shape's surface (propR = resting on it)
    float approach = 0.0f;                     // the prop's speed toward the shape at the start (m/s, > 0 = closing)
    float relSum = 0.0f;                       // |v_prop - v_shape| summed over the contact ticks
    float pushGain = 0.0f;                     // the most the prop's speed along the shape's own motion grew (m/s)
    float shapeSpeedMax = 0.0f;
    float startVel[3] = {};
    float startAlongShape = 0.0f;
};

inline void Start(ActorWatch& w, float propR, float gap, V3 n, V3 vProp, V3 vShape)
{
    w = ActorWatch{};
    w.on = true;
    w.propR = propR;
    w.startGap = gap;
    w.minGap = gap;
    w.approach = -impact::Dot(impact::Sub(vProp, vShape), n);   // n points from the shape to the prop
    w.startVel[0] = vProp.x; w.startVel[1] = vProp.y; w.startVel[2] = vProp.z;
    const float ls = impact::Len(vShape);
    w.startAlongShape = ls > 1e-3f ? impact::Dot(vProp, impact::Mul(vShape, 1.0f / ls)) : 0.0f;
}

// One tick: gap as above; vProp / vShape the prop's and the shape's (closest point's) velocity. Returns true while the watch runs.
inline bool Step(ActorWatch& w, float gap, V3 vProp, V3 vShape)
{
    if (!w.on) { return false; }
    ++w.ticks;
    if (gap < w.minGap) { w.minGap = gap; }
    if (gap <= w.propR + kWatchEnterM) {
        ++w.contactTicks;
        w.relSum += impact::Len(impact::Sub(vProp, vShape));
    }
    const float ls = impact::Len(vShape);
    if (ls > w.shapeSpeedMax) { w.shapeSpeedMax = ls; }
    if (ls > 0.2f) {
        const float along = impact::Dot(vProp, impact::Mul(vShape, 1.0f / ls));
        if (along - w.startAlongShape > w.pushGain) { w.pushGain = along - w.startAlongShape; }
    }
    if (gap > w.propR + kWatchLeaveM || w.ticks >= kWatchTicks) { w.on = false; }
    return w.on;
}

// The verdict from a finished watch.
//  - the prop's centre came within a quarter of its reach of the surface: it went INTO the actor - no collision;
//  - in contact 15+ ticks moving with the shape (mean |relative speed| < 0.4 m/s): it RIDES;
//  - the shape moved (> 0.3 m/s) and the prop gained 0.3+ m/s along that motion: the actor PUSHED it;
//  - otherwise it stopped / bounced at the surface: the engine COLLIDES them.
inline Verdict Classify(const ActorWatch& w)
{
    if (w.ticks == 0) { return Verdict::None; }
    if (w.minGap < 0.25f * w.propR) { return Verdict::PassesThrough; }
    if (w.contactTicks >= 15 && w.relSum / w.contactTicks < 0.4f) { return Verdict::Rides; }
    if (w.shapeSpeedMax > 0.3f && w.pushGain > 0.3f) { return Verdict::PushedByActor; }
    return Verdict::Collides;
}

// ---- the player's body pushing a prop ----
// A walking body (kBodyKg) meeting a prop gives it at most what a part-elastic collision does, v = vIn (1 + e) M / (M + m); a SUSTAINED
// push is limited by what legs can drive (kPushN) against the prop's sliding friction (mu m g) - a 60 kg crate takes 294 N just to
// slide, so it creeps. The cap: the collision speed x the share of the push left after friction (never under 15 %: a shove still
// rocks it). Jay: "a 3.5 kg chair flies, a 60 kg crate barely moves".
constexpr float kBodyKg = 80.0f, kRestitution = 0.2f, kPushN = 300.0f, kSlideMu = 0.5f, kG = 9.81f;
inline float PushCap(float propKg, float bodySpeedInto)
{
    if (!(propKg > 0.0f) || !(bodySpeedInto > 0.0f)) { return 0.0f; }
    const float vImp = bodySpeedInto * (1.0f + kRestitution) * kBodyKg / (kBodyKg + propKg);
    float share = (kPushN - kSlideMu * propKg * kG) / kPushN;
    share = share < 0.15f ? 0.15f : (share > 1.0f ? 1.0f : share);
    return vImp * share;
}

// The player's body as a capsule: from the feet (foot) up 1.6 m, radius kBodyR.
constexpr float kBodyR = 0.30f, kBodyH = 1.6f;
// The prop's gap to the body capsule (the prop as a ball of propR) and the outward normal (body -> prop, horizontal when beside it).
inline float BodyGap(V3 foot, V3 prop, float propR, V3* nOut)
{
    const V3 top = { foot.x, foot.y + kBodyH, foot.z };
    const V3 c = Closest(prop, foot, top);
    V3 d = impact::Sub(prop, c);
    const float l = impact::Len(d);
    if (nOut) { *nOut = l > 1e-4f ? impact::Mul(d, 1.0f / l) : V3{ 1.0f, 0.0f, 0.0f }; }
    return l - kBodyR - propR;
}

// ---- P2 (2): a prop resting on a standing actor RIDES it (test 32) ----
// Test 31 met zombies only with gore pieces spawned inside them (every watch 0-1 ticks, the zombie dying), so the engine's answer is
// still unknown; the support works either way: it only ever pushes OUT along the shape's normal and carries the shape's motion, so
// an engine that collides them already leaves it nothing to do. Per frame, with the prop's centre `pen` inside its resting distance:
//  - the normal: carry the weight's share along n (n.y g dt) and take part (kNormGain) of the gap to a gentle push-out (pen x 5 /s,
//    up to 1 m/s) - never pulls the prop in;
//  - the tangent: inside the friction angle (tan < kRideMu) take kCarryGain of the motion relative to the shape away and cancel
//    gravity's slope share (it sits and moves with the head); past it, nothing - it slides off;
//  - a blow (relative speed over kKnockOffMps, a zombie's hit / the player's swing) or a held prop: no support - it comes off.
constexpr float kRideMu = 0.6f, kNormGain = 0.5f, kCarryGain = 0.4f, kRideMinNy = 0.35f, kKnockOffMps = 3.0f, kRideSlackM = 0.04f;
enum class Ride { None, Holds, Slides, KnockedOff };
inline const char* RideName(Ride r)
{
    return r == Ride::Holds ? "HOLDS (inside the friction angle)" : r == Ride::Slides ? "SLIDES (past the friction angle)"
         : r == Ride::KnockedOff ? "KNOCKED OFF" : "none";
}
struct RideOut { Ride state = Ride::None; V3 dv; };
// pen: the prop's resting distance minus its centre's gap to the shape's surface (> 0 = sunk in); n: the shape's outward normal at the
// contact (unit); vProp / vShape velocities; dt the frame.
inline RideOut RideStep(float pen, V3 n, V3 vProp, V3 vShape, float dt)
{
    RideOut o;
    if (pen < -kRideSlackM || n.y < kRideMinNy || !(dt > 0.0f)) { return o; }
    const V3 rel = impact::Sub(vProp, vShape);
    if (impact::Len(rel) > kKnockOffMps) { o.state = Ride::KnockedOff; return o; }
    const float vn = impact::Dot(rel, n);
    const V3 relT = impact::Sub(rel, impact::Mul(n, vn));
    float want = pen * 5.0f;
    want = want < 0.0f ? 0.0f : (want > 1.0f ? 1.0f : want);
    float dvn = pen > 0.0f ? n.y * kG * dt : 0.0f;              // the weight's share, only while resting on it
    if (want > vn) { dvn += kNormGain * (want - vn); }
    const float sinT = std::sqrt(std::fmax(0.0f, 1.0f - n.y * n.y));
    const bool holds = sinT <= kRideMu * n.y;                  // tan(slope) <= mu
    o.state = holds ? Ride::Holds : Ride::Slides;
    o.dv = impact::Mul(n, dvn);
    if (holds) {
        // gravity's pull along the slope: g x the slope direction (down-slope = -(up - n n.y))
        const V3 upT = { -n.x * n.y, 1.0f - n.y * n.y, -n.z * n.y };
        o.dv = impact::Add(o.dv, impact::Add(impact::Mul(relT, -kCarryGain), impact::Mul(upT, kG * dt)));
    }
    return o;
}

// Gore pieces spawn inside the body they came from - not props on it.
inline bool IsGore(const char* mesh)
{
    if (!mesh) { return false; }
    const char* const k[] = { "body_remains", "zombie_head_part", "gore", "limb_", "_limb" };
    for (const char* x : k) {
        for (const char* p = mesh; *p; ++p) {
            const char* a = p;
            const char* b = x;
            while (*a && *b && ((*a >= 'A' && *a <= 'Z') ? *a + 32 : *a) == *b) { ++a; ++b; }
            if (!*b) { return true; }
        }
    }
    return false;
}

// The body-push comparison (Jay: "a 3.5 kg chair flies, a 60 kg crate barely moves"): the class of a prop by its real mass.
enum PushClass { kLightPush = 0, kMidPush = 1, kHeavyPush = 2 };
inline int PushClassOf(float kg) { return kg < 6.0f ? kLightPush : kg < 30.0f ? kMidPush : kHeavyPush; }

}  // namespace physcontact
