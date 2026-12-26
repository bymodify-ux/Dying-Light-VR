// tip_logic.h - ONE TIP MODEL for every sharp thing (plan 7.2, Jay: "force, speed, weight, inertia, and now SHAPE"). Engine-free.
// A held blade, a crafting blade, a sharp prop and a world spike are all a TIP: a point + the axis it pierces along, a width, a max
// depth. It goes in only when (1) it meets the skin (not the hitbox - test 35), (2) it comes in close to its own axis (the point, not
// the side), and (3) its energy along that axis breaks the skin. Otherwise a slow touch only STOPS there (S3: the hand stops at a spike
// like at a wall). The depth comes from the energy against the flesh's resistance; it comes out on FORCE, never on a timer (B0 3.4).
// Ideas from B0 research 3.3 / 3.4 (Blade & Sorcery damagers: direction / depth; Saints & Sinners: tip speed into the surface, pull-out
// force). Tests: tests/tip_logic_test.cpp.
#pragma once
#include <cmath>

namespace tip {

// Flesh numbers (tuning, named): the energy a 3 cm wide point needs to break the skin (a 1 kg knife at 1.5 m/s - stab_lodge_speed's
// old meaning), and the flesh's resistance once in (a 1 kg knife at 3 m/s goes ~9 cm in).
constexpr float kSkinJ = 1.1f;                 // J, at the reference width
constexpr float kRefWidthM = 0.03f;
constexpr float kFleshN = 60.0f;               // N: the flesh's resistance to a reference-width tip moving in (scales with width)
constexpr float kPointMaxAngleDeg = 35.0f;     // a point must come in within this of its axis
constexpr float kEdgeMaxAngleDeg = 55.0f;      // a wide blade (an edge) forgives more: it cuts in sideways
constexpr float kTouchM = 0.02f;               // the tip within this of the skin counts as touching it

struct Tip {
    float widthM;        // the tip's width where it enters (a spike 0.01, a knife 0.02, a machete 0.04)
    float maxDepthM;     // how far it can go in (a knife's blade length; a spike's length)
    bool edge;           // a wide edge (forgives the angle more) vs a point
};
// Defaults while the weapon / prop rows have no tip fields yet (plan 7.4: WEAPONS / PROPS own the rows).
inline Tip KnifeTip() { return Tip{ 0.02f, 0.12f, false }; }
inline Tip BladeTip() { return Tip{ 0.04f, 0.10f, true }; }
inline Tip SpikeTip() { return Tip{ 0.012f, 0.25f, false }; }

enum class Verdict : int {
    Away = 0,     // not at the skin (more than kTouchM off it), or moving out of it
    Glance = 1,   // at the skin but coming in from the side: slides off
    Stop = 2,     // at the skin, on its axis, too little energy: stops there (S3: the hand stops at the tip, no harm)
    Pierce = 3,   // in: stuck at a depth (S1 / S2 / S4), or the player hurt (S3)
};
inline const char* VerdictName(Verdict v)
{
    return v == Verdict::Pierce ? "PIERCE" : v == Verdict::Stop ? "stop" : v == Verdict::Glance ? "glance" : "away";
}

struct In {
    float vel[3];        // the tip's velocity relative to the body it meets, m/s, world
    float axis[3];       // the direction the tip points (out of the tip), world; need not be unit
    float massKg;        // the mass behind the tip (the held weapon + the arm, a thrown item, the falling body on a spike)
    float skinSignedM;   // the tip to the skin, metres (+ outside, - inside: bodyattach SkinHit::signedM)
};
struct Out {
    Verdict v;
    float alongMps;      // the speed along the axis (into the body)
    float angleDeg;      // between the velocity and the axis
    float energyJ;       // 0.5 m v_along^2
    float needJ;         // the energy this width needs to break the skin
    float depthM;        // the depth it reaches (Pierce only)
};

inline float SkinNeedJ(const Tip& t) { return kSkinJ * (t.widthM > 0.0f ? t.widthM / kRefWidthM : 1.0f); }

inline Out Decide(const Tip& t, const In& in)
{
    Out o{};
    o.v = Verdict::Away;
    o.needJ = SkinNeedJ(t);
    const float al = std::sqrt(in.axis[0] * in.axis[0] + in.axis[1] * in.axis[1] + in.axis[2] * in.axis[2]);
    const float vl = std::sqrt(in.vel[0] * in.vel[0] + in.vel[1] * in.vel[1] + in.vel[2] * in.vel[2]);
    if (!(al > 1.0e-6f) || !std::isfinite(vl) || !std::isfinite(in.skinSignedM)) { return o; }
    o.alongMps = (in.vel[0] * in.axis[0] + in.vel[1] * in.axis[1] + in.vel[2] * in.axis[2]) / al;
    o.angleDeg = vl > 1.0e-6f ? std::acos(std::fmax(-1.0f, std::fmin(1.0f, o.alongMps / vl))) * 57.2957795f : 0.0f;
    if (in.skinSignedM > kTouchM || o.alongMps <= 0.0f) { return o; }
    const float maxAng = t.edge ? kEdgeMaxAngleDeg : kPointMaxAngleDeg;
    if (o.angleDeg > maxAng) { o.v = Verdict::Glance; return o; }
    const float m = in.massKg > 0.05f ? in.massKg : 0.05f;
    o.energyJ = 0.5f * m * o.alongMps * o.alongMps;
    if (o.energyJ < o.needJ) { o.v = Verdict::Stop; return o; }
    // the energy left after the skin, against the flesh's resistance for this width
    const float f = kFleshN * (t.widthM > 0.0f ? t.widthM / kRefWidthM : 1.0f);
    float d = (o.energyJ - o.needJ) / (f > 1.0f ? f : 1.0f);
    // already under the skin (a slow push that started inside): at least that deep
    if (in.skinSignedM < 0.0f && -in.skinSignedM > d) { d = -in.skinSignedM; }
    o.depthM = d < t.maxDepthM ? d : t.maxDepthM;
    if (o.depthM < 0.005f) { o.depthM = 0.005f; }
    o.v = Verdict::Pierce;
    return o;
}

// The force that pulls a stuck tip out: deeper and wider = harder (a knife 8 cm in ~ 60 N). A body hanging on a spike adds its own
// weight on top (S4's joint carries that).
constexpr float kGripNPerM = 750.0f;           // N per metre of depth at the reference width (the flesh gripping the blade)
inline float PullOutN(const Tip& t, float depthM)
{
    const float d = depthM > 0.0f ? depthM : 0.0f;
    return 20.0f + kGripNPerM * d * (t.widthM > 0.0f ? t.widthM / kRefWidthM : 1.0f);
}

// ---- the per-weapon tip rows (tip_table.inc, generated by tools/weaponphys/gen_tips.py) ----
// One tip of a held weapon in its Holder frame (bladeline's frame): the point (m), the unit direction it pierces along, its width and max
// depth (m), edge 1 = a wide edge (the angle forgives more). kind: 0 a blade, 1 a head (the swing drives it in, across the
// shaft), 2 a hook (L2: heads and hooks hold harder). A mesh has 1-3 consecutive rows.
struct TipRow { const char* mesh; float p[3]; float axis[3]; float width; float depth; int edge; int kind = 0; };
inline Tip TipOf(const TipRow& r) { return Tip{ r.width, r.depth, r.edge != 0 }; }
// The rows of a NormMesh-normalised mesh name: *first = the first row, returns how many (0 = none).
inline int FindTips(const char* norm, const TipRow* rows, unsigned n, unsigned* first)
{
    if (!norm || !*norm || !rows) { return 0; }
    for (unsigned i = 0; i < n; ++i) {
        const char* a = rows[i].mesh;
        const char* b = norm;
        while (*a && *a == *b) { ++a; ++b; }
        if (*a || *b) { continue; }
        unsigned k = i;
        while (k < n) {
            const char* x = rows[k].mesh;
            const char* y = norm;
            while (*x && *x == *y) { ++x; ++y; }
            if (*x || *y) { break; }
            ++k;
        }
        if (first) { *first = i; }
        return static_cast<int>(k - i);
    }
    return 0;
}
// A Holder-frame tip to the world through the Holder's world 3x4 (rows; translation at [3] [7] [11]).
inline void TipToWorld(const float H[12], const TipRow& r, float p[3], float axis[3])
{
    for (int i = 0; i < 3; ++i) {
        p[i] = H[i * 4] * r.p[0] + H[i * 4 + 1] * r.p[1] + H[i * 4 + 2] * r.p[2] + H[i * 4 + 3];
        axis[i] = H[i * 4] * r.axis[0] + H[i * 4 + 1] * r.axis[1] + H[i * 4 + 2] * r.axis[2];
    }
    const float l = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (l > 1.0e-9f) { for (int i = 0; i < 3; ++i) { axis[i] /= l; } }
}

// The damage a tip that went in deals on its own (S1, Jay: "stick into a zombie and cause a slight amount of damage"): a few points for the
// skin plus the energy that drove it in, capped low - the game's own swing still deals the weapon's hit. Impact's scale for a blow is
// 0.12 / J above 15 J (cap 150); a stab is concentrated on a small area, so 1.5 / J above the skin, from 3 to 20.
constexpr float kStickDmgBase = 3.0f, kStickDmgPerJ = 1.5f, kStickDmgCap = 20.0f;
inline float StickDamage(const Out& o, float scale)
{
    if (o.v != Verdict::Pierce || !(scale > 0.0f)) { return 0.0f; }
    const float d = kStickDmgBase + kStickDmgPerJ * (o.energyJ > o.needJ ? o.energyJ - o.needJ : 0.0f);
    return (d < kStickDmgCap ? d : kStickDmgCap) * scale;
}

// S3: the damage a tip deals the PLAYER's hand driven onto it (or it onto the hand): 4 + 3 / J above the skin, at most 30, x scale.
constexpr float kPlayerDmgBase = 4.0f, kPlayerDmgPerJ = 3.0f, kPlayerDmgCap = 30.0f;
constexpr float kHandKg = 1.5f;        // the hand and forearm behind a reach / a shove onto a point
constexpr float kPalmRadiusM = 0.04f;  // the palm's skin from its grip point
inline float PlayerDamage(const Out& o, float scale)
{
    if (o.v != Verdict::Pierce || !(scale > 0.0f)) { return 0.0f; }
    const float d = kPlayerDmgBase + kPlayerDmgPerJ * (o.energyJ > o.needJ ? o.energyJ - o.needJ : 0.0f);
    return (d < kPlayerDmgCap ? d : kPlayerDmgCap) * scale;
}
// The hand onto a FIXED tip: the tip's velocity relative to the hand is minus the hand's; tipPoint / tipDir: the point and the way it
// points (world); palm: the hand's grip point. skinSignedM = how far the palm's skin is from the point.
inline In HandOntoTip(const float palm[3], const float vHand[3], const float tipPoint[3], const float tipDir[3])
{
    In in{};
    float d2 = 0.0f;
    for (int k = 0; k < 3; ++k) {
        in.vel[k] = -vHand[k];
        in.axis[k] = tipDir[k];
        const float e = palm[k] - tipPoint[k];
        d2 += e * e;
    }
    in.massKg = kHandKg;
    in.skinSignedM = std::sqrt(d2) - kPalmRadiusM;
    return in;
}

}  // namespace tip
