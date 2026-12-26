// physdmg_logic.h - PHYSICAL DAMAGE, the pure half (unit-tested: src/tests/physdmg_logic_test.cpp).
// Plan: docs/plans/2026-12-13-physical-damage-plan.md. Jay 2026-12-13: ALL damage from velocity, weight, inertia and force; rarity only
// sets attachment slots; and SHARPNESS IS A PART OF THE OBJECT, NOT A WEAPON CATEGORY - "An Axe has a handle that is blunt and an axe
// head that has one sharp end while the other is flat or blunt. The double bladed axe has two sharp ends on the head." A barrel with
// spikes cuts / sticks with its spikes; a sharp object sticks into a pierceable material (wood, a barrel) and never into concrete.
//
// SHAPE PROFILE: every object (weapon or prop) is a set of FEATURES in its own frame (a weapon's Holder frame):
//   kHandle - the grip shaft: blunt, light
//   kBlunt  - a striking face (a hammer face, an axe's poll, a bat's barrel); n = its outward normal, or 0 = any direction
//   kEdge   - a sharp rim; n = the direction it cuts toward (outward from the body); half = half its length along the rim
//   kPoint  - a point / spike / pick; n = the direction it pierces
// Built from the object's boxes (the weapon's oh_ hit boxes: centre + half-axes, and a thickness where the model's elements give one)
// by geometry: a thin plate is a blade, a plate across the shaft is a head whose FAR rim is the edge (both rims far = double-bitted), a
// thick head is a face, a narrow bar across the shaft is a pick, a small box sticking out is a spike.
#pragma once
#include <cmath>

namespace physdmg {

enum FeatType : int { kHandle = 0, kBlunt = 1, kEdge = 2, kPoint = 3 };
inline const char* FeatName(int t) { return t == kHandle ? "handle" : t == kBlunt ? "blunt" : t == kEdge ? "edge" : t == kPoint ? "point" : "?"; }

struct Feat {
    int   type = kBlunt;
    float p[3] = {};   // where (object frame)
    float n[3] = {};   // facing (unit) or all zero = any direction
    float half = 0.0f; // edge half-length / face radius (m)
    int   box = -1;      // the box it came from (a blade's two rims share one - ResolveSingleEdge pairs them)
};

// One box: centre, the long and second half-axis VECTORS (object frame), and the half-thickness (< 0 = unknown).
struct Box { float c[3]; float l[3]; float w[3]; float t; };

constexpr int kMaxFeat = 24;
struct Profile {
    Feat  f[kMaxFeat];
    int   n = 0;
    float mass = 1.0f;          // kg
    bool  massMeasured = false; // from the engine's physics body (else estimated from the boxes)
    int   massSrc = 0;          // MassSrc: where `mass` came from (P0: every HIT line names it)
    float comS = 0.0f;          // the centre of mass along the shaft from the object origin (m)
    float iOrigin = 0.0f;       // moment of inertia about the origin, perpendicular to the shaft (kg m2)
    float tip = 0.0f;           // the farthest extent along the shaft (m)
    float shaft[3] = { 0, 1, 0 };   // the shaft direction (object frame, unit)
    bool  thicknessKnown = false;
};

// ---- small vector helpers ----
inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
inline void Set(float o[3], float x, float y, float z) { o[0] = x; o[1] = y; o[2] = z; }
inline void Unit(const float a[3], float o[3])
{
    const float l = Len(a);
    if (l > 1e-6f) { Set(o, a[0] / l, a[1] / l, a[2] / l); } else { Set(o, 0, 0, 0); }
}
// the part of v perpendicular to the unit axis a
inline void Radial(const float v[3], const float a[3], float o[3])
{
    const float s = Dot(v, a);
    Set(o, v[0] - s * a[0], v[1] - s * a[1], v[2] - s * a[2]);
}

inline int g_addBox = -1;   // the box BuildProfile is on (stamped into each feature)
inline bool Add(Profile& pr, int type, const float p[3], const float n[3], float half)
{
    if (pr.n >= kMaxFeat) { return false; }
    Feat& f = pr.f[pr.n++];
    f.box = g_addBox;
    f.type = type;
    Set(f.p, p[0], p[1], p[2]);
    Set(f.n, n[0], n[1], n[2]);
    f.half = half;
    return true;
}

// Thresholds (m, half sizes): a plate thinner than kThinHalf is sharp-able; a box with all half sizes under kSpikeHalf off the body is a
// spike; a head rim farther than kRimFar from the shaft is a working end.
constexpr float kThinHalf = 0.006f;    // 12 mm thick plate
constexpr float kThickHalf = 0.015f;   // 30 mm - a face, never an edge
constexpr float kSpikeHalf = 0.03f;
constexpr float kRimFar = 0.035f;
constexpr float kHandleHalfW = 0.0125f;   // 25 mm wide - a grip shaft

// BuildProfile: shaft = unit shaft direction (object frame), tip = the farthest working extent along it (m), boxes, and cutHint = the
// game's data calls the item a cutting weapon (DamageType_Cut / a knife) - used ONLY where a box's thickness is unknown.
// blade (P1, may be null): blade[i] = the WEAPONS catalogue says box i lies on an edged part - it is a plate whatever its hit-box thickness.
inline void BuildProfile(const float shaft[3], float tip, const Box* boxes, int nb, bool cutHint, Profile& pr, const bool* blade = nullptr)
{
    pr = Profile{};
    pr.tip = tip;
    float a[3];
    Unit(shaft, a);
    Set(pr.shaft, a[0], a[1], a[2]);
    bool anyT = false;
    for (int i = 0; i < nb; ++i) {
        const Box& b = boxes[i];
        g_addBox = i;
        const float L = Len(b.l), W = Len(b.w);
        if (!(L > 1e-4f)) { continue; }
        float lh[3], wh[3];
        Unit(b.l, lh);
        Unit(b.w, wh);
        if (W < 1e-4f) { Set(wh, 0, 0, 0); }
        const bool tKnown = b.t >= 0.0f;
        anyT = anyT || tKnown;
        const float T = tKnown ? b.t : (cutHint ? 0.004f : 0.02f);
        const bool thin = T <= kThinHalf || (blade && blade[i]);
        float rv[3];
        Radial(b.c, a, rv);
        const float r = Len(rv);
        const float along = std::fabs(Dot(lh, a));
        // (1) a spike: small in every direction, off the main body
        if (L <= kSpikeHalf && W <= kSpikeHalf && T <= kSpikeHalf && r > 0.02f) {
            float out[3];
            Unit(rv, out);
            const float p[3] = { b.c[0] + out[0] * L, b.c[1] + out[1] * L, b.c[2] + out[2] * L };
            Add(pr, kPoint, p, out, L);
            continue;
        }
        if (along >= 0.8f) {
            // (2) along the shaft: the grip shaft, or a long blade / a club's barrel
            const float sgn = Dot(lh, a) >= 0.0f ? 1.0f : -1.0f;
            const float endP[3] = { b.c[0] + lh[0] * L * sgn, b.c[1] + lh[1] * L * sgn, b.c[2] + lh[2] * L * sgn };
            const float s0 = Dot(b.c, a) - L * along;
            if (W <= kHandleHalfW && r < 0.03f && s0 < 0.35f * tip) {
                const float none[3] = { 0, 0, 0 };
                Add(pr, kHandle, b.c, none, L);
                continue;
            }
            if (thin && W > 0.006f) {   // a blade: both long rims cut (a single-edged blade's spine needs its own data - see below)
                const float pe[3] = { b.c[0] + wh[0] * W, b.c[1] + wh[1] * W, b.c[2] + wh[2] * W };
                const float me[3] = { b.c[0] - wh[0] * W, b.c[1] - wh[1] * W, b.c[2] - wh[2] * W };
                const float mwh[3] = { -wh[0], -wh[1], -wh[2] };
                const float none[3] = { 0, 0, 0 };
                Add(pr, kEdge, pe, wh, L);
                Add(pr, kEdge, me, mwh, L);
                Add(pr, kPoint, endP, a, 0.01f);
                Add(pr, kBlunt, b.c, none, W);   // the flat of the blade
            } else {   // a club / a thick bar: its barrel strikes in any direction, its end too
                const float none[3] = { 0, 0, 0 };
                Add(pr, kBlunt, b.c, none, W > T ? W : T);
            }
            continue;
        }
        // (3) across the shaft: a head. e = its in-plane axis most perpendicular to the shaft, E its half size
        float e[3];
        float E;
        if (std::fabs(Dot(wh, a)) < along && W > 1e-4f) { Set(e, wh[0], wh[1], wh[2]); E = W; } else { Set(e, lh[0], lh[1], lh[2]); E = L; }
        const float other = (E == L) ? W : L;   // the head's size along the shaft (its "height")
        const float pp[3] = { b.c[0] + e[0] * E, b.c[1] + e[1] * E, b.c[2] + e[2] * E };
        const float pm[3] = { b.c[0] - e[0] * E, b.c[1] - e[1] * E, b.c[2] - e[2] * E };
        const float me[3] = { -e[0], -e[1], -e[2] };
        float rp[3], rm[3];
        Radial(pp, a, rp);
        Radial(pm, a, rm);
        const float dp = Len(rp), dm = Len(rm);
        const float farR = dp > dm ? dp : dm, nearR = dp > dm ? dm : dp;
        if (thin) {   // a blade head
            const float none[3] = { 0, 0, 0 };
            Add(pr, kBlunt, b.c, none, other);   // the flat of the head
            if (nearR > kRimFar && nearR / farR > 0.55f) {   // both rims well out from the shaft: double-bitted
                Add(pr, kEdge, pp, e, other);
                Add(pr, kEdge, pm, me, other);
            } else {   // the far rim cuts, the near rim (the poll) is blunt when it stands out at all
                Add(pr, kEdge, dp >= dm ? pp : pm, dp >= dm ? e : me, other);
                if (nearR > 0.02f) { Add(pr, kBlunt, dp >= dm ? pm : pp, dp >= dm ? me : e, other); }
            }
        } else if (other <= kSpikeHalf && T <= kThickHalf) {   // a narrow bar across the shaft: a pick, its far ends pierce
            if (dp > 0.05f) { Add(pr, kPoint, pp, e, 0.01f); }
            if (dm > 0.05f) { Add(pr, kPoint, pm, me, 0.01f); }
        } else {   // a thick head: hammer faces at the rims that stand out
            if (dp > 0.02f) { Add(pr, kBlunt, pp, e, other); }
            if (dm > 0.02f) { Add(pr, kBlunt, pm, me, other); }
        }
    }
    g_addBox = -1;
    pr.thicknessKnown = anyT;
    if (pr.n == 0) {   // no boxes: the tip region strikes (blunt), a cutting item also stabs with its tip
        const float p[3] = { a[0] * tip * 0.85f, a[1] * tip * 0.85f, a[2] * tip * 0.85f };
        const float none[3] = { 0, 0, 0 };
        Add(pr, kBlunt, p, none, 0.05f);
        if (cutHint) {
            const float t[3] = { a[0] * tip, a[1] * tip, a[2] * tip };
            Add(pr, kPoint, t, a, 0.01f);
        }
    }
}

// ---- single-edged blades (Jay: "edged blades") ----
// A long blade gets both rims as edges from its box alone. The game's swing trail (the model's DTrailStart1 / DTrailEnd1 helpers,
// placed by its artists along the working edge) names the edge: the rim on the trail's side cuts, the other becomes the SPINE (blunt,
// facing its way). trailMid = the trail line's middle, in the profile's frame. Returns the blades resolved; ambiguous = the trail within
// a quarter of the blade's half width of its centre plane (left double-edged - a sword, or a trail on the centre line).
inline int ResolveSingleEdge(Profile& pr, const Box* boxes, int nb, const float trailMid[3], int* ambiguous)
{
    int done = 0, amb = 0;
    for (int i = 0; i < pr.n; ++i) {
        Feat& a = pr.f[i];
        if (a.type != kEdge || a.box < 0 || a.box >= nb) { continue; }
        for (int j = i + 1; j < pr.n; ++j) {
            Feat& b = pr.f[j];
            if (b.type != kEdge || b.box != a.box || Dot(a.n, b.n) > -0.5f) { continue; }   // the opposite rim of the same blade
            const Box& bx = boxes[a.box];
            const float W = Len(bx.w);
            const float d[3] = { trailMid[0] - bx.c[0], trailMid[1] - bx.c[1], trailMid[2] - bx.c[2] };
            const float off = Dot(d, a.n);   // + = toward a's rim
            if (!(W > 1e-4f) || std::fabs(off) < 0.25f * W) { ++amb; break; }
            Feat& spine = off > 0.0f ? b : a;
            spine.type = kBlunt;
            ++done;
            break;
        }
    }
    if (ambiguous) { *ambiguous = amb; }
    return done;
}

// A per-mesh correction (dlvr_shapes.txt): 0 none, 1 flip (edge <-> spine), 2 double (both rims cut), 3 blunt (no edge / point).
enum ShapeOverride : int { kOvrNone = 0, kOvrFlip = 1, kOvrDouble = 2, kOvrBlunt = 3 };
inline void ApplyOverride(Profile& pr, int ovr)
{
    if (ovr == kOvrNone) { return; }
    for (int i = 0; i < pr.n; ++i) {
        Feat& a = pr.f[i];
        if (ovr == kOvrBlunt) {
            if (a.type == kEdge || a.type == kPoint) { a.type = kBlunt; }
            continue;
        }
        // a spine (blunt, faced, from a box that also carries an edge) and its edge
        if (a.type != kBlunt || a.box < 0 || Len(a.n) < 0.5f) { continue; }
        for (int j = 0; j < pr.n; ++j) {
            Feat& b = pr.f[j];
            if (j == i || b.box != a.box || b.type != kEdge || Dot(a.n, b.n) > -0.5f) { continue; }
            a.type = kEdge;
            if (ovr == kOvrFlip) { b.type = kBlunt; }
            break;
        }
    }
}
inline int ParseOverride(const char* w)
{
    if (!w) { return kOvrNone; }
    auto eq = [&](const char* k) { int i = 0; for (; k[i] && w[i] == k[i]; ++i) {} return k[i] == 0 && (w[i] == 0 || w[i] == ' ' || w[i] == '\t' || w[i] == '\r' || w[i] == '\n'); };
    if (eq("flip")) { return kOvrFlip; }
    if (eq("double")) { return kOvrDouble; }
    if (eq("blunt")) { return kOvrBlunt; }
    return kOvrNone;
}

// ---- props (Jay: "A barrel may have spikes on it ... it can stick to them") ----
// A prop's profile from its model elements in the prop's own frame. The biggest element is the body (a blunt face any way). Another
// element is: a SPIKE when long and thin (3x longer than wide, under 3 cm wide) and pointing away from the body, or small in every
// direction off the body; a point / edge by its name (hint 1 spike / nail / barb / stake, 2 blade / saw / glass / razor); otherwise one
// more blunt face. hints[i] per box (0 none).
inline void BuildPropProfile(const Box* boxes, int nb, const int* hints, Profile& pr)
{
    pr = Profile{};
    if (nb <= 0) { return; }
    int body = 0;
    float bestV = -1.0f;
    for (int i = 0; i < nb; ++i) {
        const float v = Len(boxes[i].l) * (Len(boxes[i].w) + 1e-3f) * ((boxes[i].t > 0 ? boxes[i].t : 0.0f) + 1e-3f);
        if (v > bestV) { bestV = v; body = i; }
    }
    const Box& B = boxes[body];
    const float none[3] = { 0, 0, 0 };
    g_addBox = body;
    Add(pr, kBlunt, B.c, none, Len(B.l));
    for (int i = 0; i < nb; ++i) {
        if (i == body) { continue; }
        g_addBox = i;
        const Box& b = boxes[i];
        const float L = Len(b.l), W = Len(b.w), T = b.t > 0.0f ? b.t : W;
        const int hint = hints ? hints[i] : 0;
        float lh[3];
        Unit(b.l, lh);
        float out[3] = { b.c[0] - B.c[0], b.c[1] - B.c[1], b.c[2] - B.c[2] };
        const float ol = Len(out);
        if (ol > 1e-4f) { Set(out, out[0] / ol, out[1] / ol, out[2] / ol); } else { Set(out, lh[0], lh[1], lh[2]); }
        const float radial = Dot(lh, out);
        const bool longThin = L >= 3.0f * W && W <= kSpikeHalf && T <= kSpikeHalf;
        const bool tiny = L <= kSpikeHalf && W <= kSpikeHalf && T <= kSpikeHalf && ol > 0.02f;
        if (hint == 1 || (longThin && std::fabs(radial) >= 0.5f) || tiny) {
            float d[3];
            if (longThin || hint == 1) {
                const float sg = radial >= 0.0f ? 1.0f : -1.0f;
                Set(d, lh[0] * sg, lh[1] * sg, lh[2] * sg);
            } else {
                Set(d, out[0], out[1], out[2]);
            }
            const float tipL = longThin || hint == 1 ? L : L;
            const float p[3] = { b.c[0] + d[0] * tipL, b.c[1] + d[1] * tipL, b.c[2] + d[2] * tipL };
            Add(pr, kPoint, p, d, 0.01f);
        } else if (hint == 2) {   // a blade / saw / glass: its rim farthest from the body cuts
            float wh[3];
            Unit(b.w, wh);
            const float sg = Dot(wh, out) >= 0.0f ? 1.0f : -1.0f;
            const float n[3] = { wh[0] * sg, wh[1] * sg, wh[2] * sg };
            const float p[3] = { b.c[0] + n[0] * W, b.c[1] + n[1] * W, b.c[2] + n[2] * W };
            Add(pr, kEdge, p, n, L);
        } else {
            Add(pr, kBlunt, b.c, none, L);
        }
    }
    g_addBox = -1;
}
// The element-name hint: 1 point (spike / nail / barb / stake / spear / thorn), 2 edge (blade / saw / glass / razor / shard), 0 none.
inline int NameHint(const char* nm)
{
    if (!nm) { return 0; }
    char low[64];
    int i = 0;
    for (; nm[i] && i < 63; ++i) { const char c = nm[i]; low[i] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
    low[i] = 0;
    auto has = [&](const char* k) {
        for (int a = 0; low[a]; ++a) { int b = 0; while (k[b] && low[a + b] == k[b]) { ++b; } if (!k[b]) { return true; } }
        return false;
    };
    if (has("spike") || has("nail") || has("barb") || has("stake") || has("spear") || has("thorn")) { return 1; }
    if (has("blade") || has("saw") || has("glass") || has("razor") || has("shard")) { return 2; }
    return 0;
}

// ---- P0: where a weapon's mass comes from, best first ----
// 1. the engine: a dropped copy's physics body, weighed live (PhysDmgNoteMass);
// 2. the engine's weights recorded in test 28d (kSeedMass) - the same numbers, known before the first drop;
// 3. (P1) the WEAPONS catalogue file;
// 4. the box guess, rescaled (kBoxMassScale). The hand (weapon_fists) has its own value.
// The engine's masses are GAME masses, not real ones (a machete 0.29 kg, a knife 0.20, a hatchet 0.58) - consistent with each other, which
// is what the feel needs; the calibration below maps them to the game's damage.
enum MassSrc : int { kMassBox = 0, kMassSeed = 1, kMassEngine = 2, kMassCatalogue = 3, kMassHand = 4 };
inline const char* MassSrcName(int s)
{
    return s == kMassEngine ? "engine" : s == kMassSeed ? "engine, recorded in test 28d" : s == kMassCatalogue ? "catalogue"
         : s == kMassHand ? "the hand" : "box guess";
}
// Test 28d: 22 weapons weighed by the engine against the box guess - the median ratio 0.115 (range 0.05-0.45: the oh_ boxes are hit
// volumes, far larger than the steel). A box guess is the last resort and may still be 2-4x off.
constexpr float kBoxMassScale = 0.115f;
constexpr float kHandKg = 0.40f;
// An engine weight outside this is not the item's body (test 28d: wn_bow_composite_a "weighed" 17 kg).
constexpr float kEngineMassMin = 0.05f, kEngineMassMax = 12.0f;
inline bool EngineMassPlausible(float kg) { return std::isfinite(kg) && kg >= kEngineMassMin && kg <= kEngineMassMax; }
struct SeedMass { const char* mesh; float kg; };
// [dlvr_physics.log, test 28d, 2026-12-13] "'<mesh>' weighed by the engine: <kg> kg (a dropped copy's physics body)"
inline constexpr SeedMass kSeedMass[] = {
    { "wn_cleaver_a", 0.29f },     { "wn_cleaver_e", 0.42f },      { "wn_khopesh_a", 0.65f },        { "wn_long_knife_a", 0.25f },
    { "wn_long_knife_b", 0.20f },  { "wn_long_knife_c", 0.30f },   { "wn_long_knife_e", 0.21f },     { "wn_machete_a", 0.29f },
    { "wn_machete_b", 0.27f },     { "wn_machete_c", 0.31f },      { "wn_military_showel_a", 0.47f }, { "wn_reed_knife_a", 0.55f },
    { "wn_short_axe_a", 0.58f },   { "wn_short_axe_d", 0.61f },    { "wn_short_axe_e", 0.58f },      { "wn_short_knife_d", 0.22f },
    { "wn_short_knife_e", 0.20f }, { "wn_short_sword_b", 0.47f },  { "wn_sickle_a", 0.95f },         { "wn_sickle_b", 1.01f },
    { "wn_sickle_d", 0.87f },      { "wn_sickle_e", 0.69f },       { "wn_submachine_a", 0.75f },
};
inline bool MeshEq(const char* a, const char* b)
{
    if (!a || !b) { return false; }
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
// The mass to build with before any live weighing (normalised mesh name): > 0 and *src set, or 0 = none (use the boxes).
inline float KnownMass(const char* normMesh, int* src)
{
    if (MeshEq(normMesh, "weapon_fists")) { if (src) { *src = kMassHand; } return kHandKg; }
    for (const SeedMass& e : kSeedMass) { if (MeshEq(normMesh, e.mesh)) { if (src) { *src = kMassSeed; } return e.kg; } }
    return 0.0f;
}

// ---- P0: a contact speed you can trust ----
// Test 28d's HIT speeds came from ONE frame of the holder pose: 27, 41, 48 and 59 m/s tips (a real swing tops out near 10-15 m/s). A
// late / doubled pose sample divides a two-frame move by one frame's time. The fix: the move over a short WINDOW (the newest sample at
// least windowMinS old, at most windowMaxS), then a cap a human arm can reach: omegaMax x (arm length + the point's distance from grip).
struct SpeedCfg {
    float windowMinS = 0.035f;
    float windowMaxS = 0.100f;
    float armLenM = 0.65f;     // shoulder to grip (MAIN request: the rig's real arm length)
    float omegaMax = 14.0f;    // rad/s - the whole arm swinging about the shoulder
};
// Which past sample to measure against. ages[i] = seconds since sample i (i = 0 the newest PAST sample, rising). -1 = none usable.
// The first sample at least windowMinS old; if every one is younger, the oldest; nothing older than windowMaxS.
inline int PickWindow(const double* ages, int n, const SpeedCfg& c)
{
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (!(ages[i] > 0.0) || ages[i] > c.windowMaxS) { break; }
        best = i;
        if (ages[i] >= c.windowMinS) { break; }
    }
    return best;
}
inline float SpeedCap(float distFromGrip, const SpeedCfg& c)
{
    return c.omegaMax * (c.armLenM + (distFromGrip > 0.0f ? distFromGrip : 0.0f));
}
// Scale v down to the cap; true = it was capped.
inline bool CapVel(float v[3], float cap)
{
    const float l = Len(v);
    if (!(l > cap) || !(cap > 0.0f)) { return false; }
    const float k = cap / l;
    for (int i = 0; i < 3; ++i) { v[i] *= k; }
    return true;
}

// ---- mass and inertia from the boxes (when the engine's body mass is not known) ----
// Densities x fill (a box is the hit volume, not the solid): wood handle 700 x 0.5, metal 7800 x 0.45 for a thin plate (a blade is a
// wedge), 7800 x 0.35 for a thick head (holes, a socket).
inline void MassFromBoxes(const float shaft[3], const Box* boxes, int nb, bool cutHint, Profile& pr, float measuredKg)
{
    float a[3];
    Unit(shaft, a);
    float m = 0.0f, ms = 0.0f, I = 0.0f;
    for (int i = 0; i < nb; ++i) {
        const Box& b = boxes[i];
        const float L = Len(b.l), W = Len(b.w);
        const float T = b.t >= 0.0f ? b.t : (cutHint ? 0.004f : 0.02f);
        const float vol = 8.0f * L * (W > 0.002f ? W : 0.002f) * (T > 0.002f ? T : 0.002f);
        float lh[3];
        Unit(b.l, lh);
        float rv[3];
        Radial(b.c, a, rv);
        const bool handle = std::fabs(Dot(lh, a)) >= 0.8f && W <= kHandleHalfW && Len(rv) < 0.03f;
        const float rho = handle ? 700.0f * 0.5f : (T <= kThinHalf ? 7800.0f * 0.45f : 7800.0f * 0.35f);
        const float mi = vol * rho;
        const float d2 = Dot(b.c, b.c);
        m += mi;
        ms += mi * Dot(b.c, a);
        I += mi * (d2 + (L * L + W * W) / 3.0f);
    }
    if (!(m > 0.0f)) { m = 1.0f; I = 1.0f * pr.tip * pr.tip / 3.0f; ms = 0.5f * pr.tip; }
    float k = kBoxMassScale;
    if (measuredKg > 0.05f) { k = measuredKg / m; pr.massMeasured = true; }
    pr.mass = m * k;
    if (pr.mass < 0.1f) { pr.mass = 0.1f; }
    if (pr.mass > 60.0f) { pr.mass = 60.0f; }
    pr.comS = ms / m;
    pr.iOrigin = I * k;
}

// ---- materials: the engine's surface ids (data/enums/surface_id.def) ----
enum Surface : int {
    kSrfUnknown = 0, kSrfFlexible = 1, kSrfFire = 2, kSrfWater = 3, kSrfSnow = 4, kSrfSand = 5, kSrfGravel = 6, kSrfGrass = 7,
    kSrfGround = 8, kSrfMud = 9, kSrfFlesh = 10, kSrfRubber = 11, kSrfWood = 12, kSrfPlastic = 13, kSrfTarmac = 14, kSrfGlass = 15,
    kSrfIce = 16, kSrfMetal = 17, kSrfStone = 18, kSrfCount = 19
};
constexpr unsigned kSrfFlagBlockAttach = 0x1000;   // SRF_FLAG_BLOCK_ATTACH (data/surface.def): nothing sticks, whatever it is made of
inline const char* SurfaceName(int s)
{
    static const char* const k[kSrfCount] = { "unknown", "flexible", "fire", "water", "snow", "sand", "gravel", "grass", "ground", "mud",
                                              "flesh", "rubber", "wood", "plastic", "tarmac", "glass", "ice", "metal", "stone" };
    return s >= 0 && s < kSrfCount ? k[s] : "?";
}
// Pierce resistance: joules per metre a POINT needs to go in (an edge needs kEdgeResist x). < 0 = never pierced (stone, tarmac, glass,
// ice - and anything flagged BLOCK_ATTACH). Thin sheet metal (a barrel, a car door) takes a hard thrust.
constexpr float kEdgeResist = 2.5f;
inline float PierceResist(int surface, unsigned flags)
{
    if (flags & kSrfFlagBlockAttach) { return -1.0f; }
    switch (surface) {
    case kSrfFlesh: return 150.0f;
    case kSrfFlexible: return 200.0f;
    case kSrfSnow: case kSrfSand: case kSrfGrass: case kSrfGround: case kSrfMud: return 300.0f;
    case kSrfPlastic: return 500.0f;
    case kSrfRubber: return 600.0f;
    case kSrfWood: return 900.0f;
    case kSrfMetal: return 6000.0f;
    case kSrfUnknown: return 1500.0f;
    default: return -1.0f;   // fire, water, gravel, tarmac, glass, ice, stone
    }
}

// ---- the strike ----
struct StrikeCfg {
    float armKg = 1.0f;          // the arm / wrist driving the grip (strength scales this - plan "Strength")
    float minSpeed = 1.5f;       // below this a contact does no damage (m/s)
    float perJCut = 6.0f;        // damage per joule of a cut with the edge square-on
    float perJBlunt = 4.0f;
    float perJStab = 7.0f;
    float perJHandle = 1.0f;
    float scale = 1.0f;          // physical_damage_scale
};
constexpr float kOmniScore = 0.7f;
struct Strike {
    int   feat = -1;             // the leading feature
    int   type = kBlunt;         // the damage kind (an edge striking flat counts as blunt)
    float speed = 0.0f;          // the contact point's speed (m/s)
    float into = 0.0f;           // its speed along the feature's facing (m/s)
    float align = 0.0f;          // cos(motion, facing) - 1 = the edge leads square-on
    float mEff = 0.0f;           // effective mass at the contact (kg)
    float energy = 0.0f;         // J
    float momentum = 0.0f;       // N s
    float damage = 0.0f;         // game health units before the calibration
};

// The effective mass at a point dist from the grip: the weapon pivoting about the grip (I_grip / d^2, never above its mass) plus the
// arm's share. iGrip = the inertia about the GRIP (parallel axis from the origin's).
inline float EffMass(const Profile& pr, float gripS, float dist, float armKg)
{
    const float d0 = pr.comS - gripS;
    float iGrip = pr.iOrigin - pr.mass * pr.comS * pr.comS + pr.mass * d0 * d0;   // move the axis: origin -> COM -> grip
    if (iGrip < 1e-4f) { iGrip = 1e-4f; }
    const float d = dist < 0.08f ? 0.08f : dist;
    float m = iGrip / (d * d);
    if (m > pr.mass) { m = pr.mass; }
    return m + armKg;
}

// Pick the leading feature and the damage. vel[i] = feature i's world velocity this frame, nw[i] = its facing in the world (zero =
// any), dist[i] = its distance from the grip (m), gripS = the grip along the shaft.
inline void Score(Strike& s, const StrikeCfg& c);
inline Strike StrikeOf(const Profile& pr, const float (*vel)[3], const float (*nw)[3], const float* dist, float gripS, const StrikeCfg& c)
{
    Strike s;
    float best = -1.0f;
    for (int i = 0; i < pr.n; ++i) {
        const float sp = Len(vel[i]);
        const bool dir = Len(nw[i]) > 0.5f;
        const float into = dir ? Dot(vel[i], nw[i]) : sp;
        float score = dir ? into : kOmniScore * sp;   // a square-on edge / point / face beats a flat; 45 deg is the crossover
        if (pr.f[i].type == kHandle) { score *= 0.5f; }   // the handle leads only when nothing else does
        if (score > best) {
            best = score;
            s.feat = i;
            s.speed = sp;
            s.into = into;
            s.align = sp > 1e-3f ? into / sp : 0.0f;
        }
    }
    if (s.feat < 0) { return s; }
    const Feat& f = pr.f[s.feat];
    s.mEff = EffMass(pr, gripS, dist[s.feat], c.armKg);
    s.type = f.type;
    if (f.type == kEdge && s.align < 0.5f) { s.type = kBlunt; }      // the flat of the blade
    if (f.type == kPoint && s.align < 0.7f) { s.type = kBlunt; }     // a point dragged sideways
    Score(s, c);
    return s;
}

// The energy, momentum and damage of a strike from its type, effective mass, speed and alignment - StrikeOf's last step, and P1's
// rescoring when the WEAPONS catalogue knows the part that struck (Rescore).
inline void Score(Strike& s, const StrikeCfg& c)
{
    const float v = s.speed;
    s.energy = 0.5f * s.mEff * v * v;
    s.momentum = s.mEff * v;
    s.damage = 0.0f;
    if (v < c.minSpeed || s.into <= 0.0f) { return; }
    float perJ = c.perJBlunt;
    float q = 1.0f;
    if (s.type == kEdge) { perJ = c.perJCut; q = (s.align - 0.3f) / 0.7f; }
    else if (s.type == kPoint) { perJ = c.perJStab; q = s.align; }
    else if (s.type == kHandle) { perJ = c.perJHandle; }
    if (q < 0.0f) { q = 0.0f; }
    if (q > 1.0f) { q = 1.0f; }
    s.damage = s.energy * perJ * q * c.scale;
}
inline void Rescore(Strike& s, int type, float mEff, const StrikeCfg& c)
{
    s.type = type;
    if (mEff > 0.0f && std::isfinite(mEff)) { s.mEff = mEff; }
    Score(s, c);
}

// How deep the strike goes into a material (m): the energy along the facing against the resistance. < 0 = it cannot go in at all.
inline float Depth(const Strike& s, int featType, int surface, unsigned flags)
{
    const float r = PierceResist(surface, flags);
    if (r < 0.0f) { return -1.0f; }
    if (featType != kPoint && featType != kEdge) { return 0.0f; }
    if (s.type != featType) { return 0.0f; }   // flat / sideways: no bite
    const float eInto = 0.5f * s.mEff * s.into * s.into;
    return eInto / (r * (featType == kEdge ? kEdgeResist : 1.0f));
}
// It stays in: a point 2 cm deep, an edge (a chop into wood) 1.5 cm.
inline bool Sticks(float depth, int featType) { return depth >= (featType == kPoint ? 0.02f : 0.015f); }

// ---- P0: the physical -> game damage curve ----
// The reference hit: a common one-handed blade (engine mass ~0.3 kg - effective mass at the tip ~0.15 kg + the arm's 1.0) cutting
// square-on at 8 m/s = 37 J = physical 221 (perJCut 6). The curve: game damage = physical x levelBase / RefPhysical - so the reference
// hit deals what the game's own hit deals today (levelBase = the MEDIAN of every weapon's measured game damage this session: the
// player's level and gear, never one weapon's rarity), and everything else follows the energy: half the speed = a quarter of it.
constexpr float kRefSpeed = 8.0f, kRefMEff = 1.15f;
inline float RefPhysical(const StrikeCfg& c) { return 0.5f * kRefMEff * kRefSpeed * kRefSpeed * c.perJCut; }
inline float GameDamageOf(float dPhys, float levelBase, const StrikeCfg& c)
{
    if (!(dPhys > 0.0f) || !(levelBase > 0.0f)) { return 0.0f; }
    return dPhys * levelBase / RefPhysical(c);
}
// The median of v[0..n) (sorts v in place). 0 for n <= 0.
inline float MedianOf(float* v, int n)
{
    if (n <= 0) { return 0.0f; }
    for (int i = 1; i < n; ++i) { const float x = v[i]; int j = i - 1; while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; --j; } v[j + 1] = x; }
    return n & 1 ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
}

// ---- delivery: the game's hit carries our number ----
// The multiplier for the game's hit so it deals dPhys, given this item's calibrated game damage per hit (<= 0 = not yet measured: x1, the
// hit that measures it). Clamped 0..8.
inline float HitMul(float dPhys, float gameBase)
{
    if (!(gameBase > 0.0f)) { return 1.0f; }
    float m = dPhys / gameBase;
    if (!(m >= 0.0f)) { m = 0.0f; }
    return m > 8.0f ? 8.0f : m;
}
// The calibration update from one measured hit: delta = the health it took, mul = the multiplier it carried, killed = the target died
// (the drop is truncated - not a sample). Exponential average, the first sample taken whole.
inline float Calibrate(float base, float delta, float mul, bool killed, int& samples)
{
    if (killed || !(mul > 0.05f) || !(delta > 0.0f)) { return base; }
    const float sample = delta / mul;
    base = samples == 0 ? sample : base + 0.25f * (sample - base);
    ++samples;
    return base;
}

// ---- HIT4: a worn weapon ----
// The game swaps the mesh of a weapon that wears ("wn_x" -> "wn_x_dm_a" -> "_dm_b"). Its whole one's name; false = not a worn name.
inline bool WornBase(const char* mesh, char* out, size_t n)
{
    if (!out || !n) { return false; }
    out[0] = 0;
    size_t len = 0;
    while (mesh && mesh[len]) { ++len; }
    if (len < 6 || len - 5 >= n || mesh[len - 5] != '_' || mesh[len - 4] != 'd' || mesh[len - 3] != 'm' || mesh[len - 2] != '_' || mesh[len - 1] < 'a' || mesh[len - 1] > 'z') { return false; }
    for (size_t i = 0; i < len - 5; ++i) { out[i] = mesh[i]; }
    out[len - 5] = 0;
    return true;
}
// One calibration for a weapon in every state of wear. The multiplier is our number / the game's number: with the worn weapon's own, weaker number it
// would give back what the wear takes. So a worn blow is divided by the LARGER of the two: the whole one's, or its own when the whole one's was measured
// too low (limb hits) or not at all. It never deals more than our number on average, and less as far as the game's wear goes.
struct Calib { float base; int samples; float worn; int wornSamples; };
inline float CalibBase(const Calib& c, bool worn) { return worn && c.worn > c.base ? c.worn : c.base; }   // 0 = this hit measures it (x1)
inline void CalibNote(Calib& c, float delta, float mul, bool killed, bool worn)
{
    if (worn) { c.worn = Calibrate(c.worn, delta, mul, killed, c.wornSamples); } else { c.base = Calibrate(c.base, delta, mul, killed, c.samples); }
}
inline float CalibLevel(const Calib& c) { return c.samples > 0 ? c.base : c.wornSamples > 0 ? c.worn : 0.0f; }   // this weapon's share in the level

}  // namespace physdmg
