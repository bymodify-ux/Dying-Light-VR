// bodydrag_logic.h - B4 (plan 6.3 / 9.3): the hand drags the WHOLE ragdoll, not one body on a capped spring. Engine-free; tests:
// tests/bodydrag_logic_test.cpp.
//
// Test 36: bodygrab's spring pushed ONE 8.2 kg body of a 90 kg ragdoll, capped at mass x 80 m/s^2 = 654 N - pinned at the cap 71-100 % of
// the time, the grab point trailing the hand by up to 2.6 m. Here: a PD on the GRAB POINT (B2's skin point) with the WHOLE ragdoll's mass
// (a critically damped spring of drag_hz), the total force capped by the player's strength (drag_max_n: below a 90 kg body's weight, so
// a corpse is dragged, not lifted by one arm), split over every body: the grabbed one takes grabShare of it (the limb leads; the ragdoll's
// own joints carry the rest) and the others the remainder by mass, each body capped at its mass x bodyMaxAccel (no body is flung).
// A true hand JOINT needs a hand body of our own (engine body creation - not found yet, B5 / plan 5.3); this is the force-split route
// the plan allows (9.3 item 2). It replaces the spring: bodygrab stops pushing while PhysAttachDrives(hand) is true.
#pragma once
#include <cmath>

namespace bodydrag {

constexpr int kMaxBodies = 32;

struct Cfg {
    float hz = 3.0f;              // the drive's natural frequency (the trail closes in ~1 / hz s)
    float zeta = 1.0f;            // damping ratio (1 = critical: no overshoot)
    float maxN = 700.0f;          // the player's pull at most (N): 90 kg weighs 883 N - one arm drags it, does not lift it
    float grabShare = 0.3f;       // the grabbed body's share of the spring (0.5 until PX3)
    float grabDamp = 0.7f;        // ... of the damping: this x its share of the whole mass (PX3, below)
    float bodyMaxAccel = 60.0f;   // m/s^2: no single body is pushed harder than this x its mass
    float breakM = 0.9f;          // the grab point this far from the hand: the hold breaks (the body is too heavy / stuck)
};

struct Body { float m; float p[3]; float v[3]; };

struct Out {
    float f[kMaxBodies][3];   // the force per body (N, world)
    float total[3];           // their sum
    float mag;                // |total|
    float wantN;              // what the PD asked for before the strength cap
    float massKg;             // the whole ragdoll
    float errM;               // |hand - grab point|
    bool capped;              // the strength cap bit
    bool broken;              // errM past breakM
};

// PX3 (round 19): WHY A DRAGGED BODY SHOOK. The damping is worked out for the whole 90 kg, and half of it went onto the ONE grabbed limb: 8 kg took in one
// physics step (20 ms) four times the push that would have stopped it, shot past, and took as much the other way in the next - for as long as it was held
// (75-110 m/s2 at the limb in the test's small model). Now each body gets no more damping than its own mass can take in a step; the rest of the ragdoll takes
// the difference, so the pull on the whole is what it was.
// And the hold came on with the whole gap between palm and skin at once: the gap closes over kComeInS now.
constexpr float kComeInS = 0.2f;
inline float ComeIn(float sinceGrab) { return sinceGrab <= 0.0f ? 1.0f : std::exp(-sinceGrab / kComeInS); }
// A force is added up until the next physics step (50 Hz): an update gives its share of one. x 1.2 = what 60 updates a second gave, where Jay tuned the pull.
constexpr float kStepS = 0.02f, kAsTuned = 1.2f;
inline float ShareOf(float dt) { return kAsTuned * std::fmax(0.0f, std::fmin(dt, 0.05f)) / kStepS; }

inline float Len(const float a[3]) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

// bodies[0..n): every ragdoll body; grabbed: the one holding the grab point (-1 = unknown: all by mass). grabPt / grabVel: the grab
// point and its velocity (world); hand / handVel: the hand's. Bodies with no mass get no force.
inline Out Drive(const Body* b, int n, int grabbed, const float grabPt[3], const float grabVel[3], const float hand[3],
                 const float handVel[3], const Cfg& c)
{
    Out o{};
    if (!b || n <= 0) { return o; }
    if (n > kMaxBodies) { n = kMaxBodies; }
    float M = 0.0f;
    for (int i = 0; i < n; ++i) { M += b[i].m > 0.0f ? b[i].m : 0.0f; }
    o.massKg = M;
    float e[3], dv[3];
    for (int k = 0; k < 3; ++k) { e[k] = hand[k] - grabPt[k]; dv[k] = handVel[k] - grabVel[k]; }
    o.errM = Len(e);
    o.broken = o.errM > c.breakM;
    if (!(M > 0.0f) || o.broken || !std::isfinite(o.errM)) { return o; }
    const float w = 6.2831853f * c.hz;
    float F[3], D[3];   // all of it; the damping's part of it
    for (int k = 0; k < 3; ++k) { D[k] = M * 2.0f * c.zeta * w * dv[k]; F[k] = M * w * w * e[k] + D[k]; }
    o.wantN = Len(F);
    if (o.wantN > c.maxN && o.wantN > 0.0f) {
        for (float& x : F) { x *= c.maxN / o.wantN; }
        for (float& x : D) { x *= c.maxN / o.wantN; }
        o.capped = true;
    }
    const bool hasGrab = grabbed >= 0 && grabbed < n && b[grabbed].m > 0.0f;
    const float share = hasGrab ? c.grabShare : 0.0f;
    const float restM = M - (hasGrab ? b[grabbed].m : 0.0f), damp = hasGrab ? std::fmin(share, c.grabDamp * b[grabbed].m / M) : 0.0f;
    for (int i = 0; i < n; ++i) {
        if (!(b[i].m > 0.0f)) { continue; }
        float s, sd;   // its share of the spring, of the damping
        if (hasGrab && i == grabbed) { s = restM > 0.0f ? share : 1.0f; sd = restM > 0.0f ? damp : 1.0f; }
        else { s = restM > 0.0f ? (1.0f - share) * b[i].m / restM : 0.0f; sd = restM > 0.0f ? (1.0f - damp) * b[i].m / restM : 0.0f; }
        float fi[3];
        for (int k = 0; k < 3; ++k) { fi[k] = (F[k] - D[k]) * s + D[k] * sd; }
        const float cap = b[i].m * c.bodyMaxAccel, fl = Len(fi);
        if (fl > cap && fl > 0.0f) { for (float& x : fi) { x *= cap / fl; } }
        for (int k = 0; k < 3; ++k) { o.f[i][k] = fi[k]; o.total[k] += fi[k]; }
    }
    o.mag = Len(o.total);
    return o;
}

}  // namespace bodydrag
