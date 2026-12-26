// weaponbody_logic.h - W1: A HELD WEAPON STOPS ON A BODY (plan 2026-12-15-one-sword-one-rifle-one-hold.md). Engine-free.
// The weapon is a set of capsules built from its own oh_ boxes (its real, leaning line; a plate = capsules side by side across it). The
// DRAWN weapon is a follower of the real one ("god object"): each update it goes from where it was drawn last toward where the hand puts
// it, in steps no longer than kStepM at any point of the weapon, and after each step it is moved out of the bodies it went into. So a
// fast swing cannot skip a limb, a held-back blade slides along the surface, and it is free again as soon as its way is.
// Only the POSITION is held back: the weapon always turns with the wrist. Tests: tests/weaponbody_logic_test.cpp.
#pragma once
#include <cmath>
#include <cstring>

namespace wbody {

// PERF-W: a list of shapes by name (body, bone, number on it). First, then next[]: every entry that can have that name, in the list's own order -
// so the first match is the one a walk of the whole list finds, two of the same name included.
template <int N> struct ShapeIndex {
    static constexpr int kHeads = 128;
    short head[kHeads], tail[kHeads], next[N];
    ShapeIndex() { Clear(); }
    void Clear() { for (int i = 0; i < kHeads; ++i) { head[i] = tail[i] = -1; } }
    static unsigned At(int id, int bone, int k) { return (static_cast<unsigned>(id) * 0x9E3779B1u + static_cast<unsigned>(bone) * 0x85EBCA6Bu + static_cast<unsigned>(k) * 0xC2B2AE35u) >> 25; }
    int First(int id, int bone, int k) const { return head[At(id, bone, k)]; }
    void Put(int i, int id, int bone, int k)   // i = 0, 1, 2 ... since Clear
    {
        const unsigned h = At(id, bone, k);
        next[i] = -1;
        if (head[h] < 0) { head[h] = static_cast<short>(i); } else { next[tail[h]] = static_cast<short>(i); }
        tail[h] = static_cast<short>(i);
    }
};

constexpr float kStepM = 0.03f;          // the longest way any point of the weapon goes between two looks (thinnest limb + blade: 11 cm)
constexpr float kLetStepM = 0.01f;       // with a blade in the flesh: it may stand near a limb's middle, a longer step would carry it over
constexpr int   kMaxSteps = 40;          // a hitch: longer steps, never more of them
constexpr int   kPushIters = 10;         // pushes per step (two limbs at once)
constexpr float kMinRadiusM = 0.010f;    // a blade's capsule: thinner than that is not felt
constexpr float kPlateGapM = 0.040f;     // capsules across a plate stand no further apart than this
constexpr float kLetOutMps = 1.5f;       // a weapon that starts inside a body is let out at this speed, not flung
constexpr float kCatchUpMps = 5.0f;      // the way back to the hand once nothing holds the weapon
constexpr float kJumpM = 0.5f;           // the hand jumped (teleport, cutscene): start again
constexpr float kJumpMps = 25.0f;        // but a long update with a fast swing in it is no jump (L3)
constexpr float kHeldJumpM = 1.5f;       // a weapon that is held back starts again only for a jump this long: starting again = through the body
// M7 (test 48: held back 1.2 m, then let through): there is no way through. Where the hand has taken the weapon past a body, it slides off it: across the
// way to the hand, on the side that is clear soonest, touching all the time - then it comes back to the hand. No way round = it stays on the surface.
constexpr float kSlideAtM = 0.40f;       // held back further than this, the hand's own place for it clear: it slides off
constexpr float kSlideEndM = 0.25f;      // the hand came back: it only rests again
constexpr float kSlideMps = 4.0f;
constexpr float kSlideMaxM = 1.5f;       // a longer way round is none
constexpr int   kSlideDirs = 8, kSlideLook = 6;   // sides looked at; how many updates between two looks
constexpr int   kMaxCaps = 32, kMaxShapes = 128, kMaxPairs = 32;

struct Cap { float a[3], b[3], r; };                       // Holder frame
struct Shape { int id; int bone; float a[3], b[3], r; float a0[3], b0[3]; bool fresh; };   // world: now, and (a0 b0) an update ago; fresh = first seen
// a pair (enemy, bone) the weapon may be inside of, and how deep
struct Pair { int id, bone; float allow; };

inline float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline float Len(const float a[3]) { return std::sqrt(Dot(a, a)); }
inline void Sub(const float a[3], const float b[3], float o[3]) { for (int k = 0; k < 3; ++k) { o[k] = a[k] - b[k]; } }
inline bool Fin(const float* a, int n) { for (int i = 0; i < n; ++i) { if (!std::isfinite(a[i])) { return false; } } return true; }

// rotations: row-major 3x3 inside an mtx34 (translation at 3 / 7 / 11)
struct Pose { float q[4]; float p[3]; };                   // x y z w
inline void FromM34(const float m[12], Pose* o)
{
    const float r[3][3] = { { m[0], m[1], m[2] }, { m[4], m[5], m[6] }, { m[8], m[9], m[10] } };
    const float t = r[0][0] + r[1][1] + r[2][2];
    float* q = o->q;
    if (t > 0.0f) {
        const float s = std::sqrt(t + 1.0f) * 2.0f;
        q[3] = 0.25f * s; q[0] = (r[2][1] - r[1][2]) / s; q[1] = (r[0][2] - r[2][0]) / s; q[2] = (r[1][0] - r[0][1]) / s;
    } else {
        int i = r[1][1] > r[0][0] ? 1 : 0;
        if (r[2][2] > r[i][i]) { i = 2; }
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        const float s = std::sqrt(std::fmax(1.0e-12f, 1.0f + r[i][i] - r[j][j] - r[k][k])) * 2.0f;
        q[i] = 0.25f * s; q[3] = (r[k][j] - r[j][k]) / s; q[j] = (r[j][i] + r[i][j]) / s; q[k] = (r[k][i] + r[i][k]) / s;
    }
    const float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; ++i) { q[i] = l > 1.0e-9f ? q[i] / l : (i == 3 ? 1.0f : 0.0f); }
    o->p[0] = m[3]; o->p[1] = m[7]; o->p[2] = m[11];
}
inline void Nlerp(const float a[4], const float b[4], float t, float o[4])
{
    const float s = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f ? -1.0f : 1.0f;
    float l = 0.0f;
    for (int i = 0; i < 4; ++i) { o[i] = a[i] * (1.0f - t) + s * b[i] * t; l += o[i] * o[i]; }
    l = std::sqrt(l);
    for (int i = 0; i < 4; ++i) { o[i] = l > 1.0e-9f ? o[i] / l : (i == 3 ? 1.0f : 0.0f); }
}
inline void Rot(const float q[4], const float v[3], float o[3])
{
    const float tx = 2.0f * (q[1] * v[2] - q[2] * v[1]), ty = 2.0f * (q[2] * v[0] - q[0] * v[2]), tz = 2.0f * (q[0] * v[1] - q[1] * v[0]);
    o[0] = v[0] + q[3] * tx + (q[1] * tz - q[2] * ty);
    o[1] = v[1] + q[3] * ty + (q[2] * tx - q[0] * tz);
    o[2] = v[2] + q[3] * tz + (q[0] * ty - q[1] * tx);
}

// closest points of two segments (Ericson 5.1.9): the distance, c1 on the first, c2 on the second
inline float SegSeg(const float p1[3], const float q1[3], const float p2[3], const float q2[3], float c1[3], float c2[3])
{
    float d1[3], d2[3], r[3];
    Sub(q1, p1, d1); Sub(q2, p2, d2); Sub(p1, p2, r);
    const float a = Dot(d1, d1), e = Dot(d2, d2), f = Dot(d2, r);
    auto C = [](float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; };
    float s = 0.0f, t = 0.0f;
    if (a <= 1e-8f) { t = e > 1e-8f ? C(f / e) : 0.0f; }
    else {
        const float c = Dot(d1, r);
        if (e <= 1e-8f) { s = C(-c / a); }
        else {
            const float b = Dot(d1, d2), den = a * e - b * b;
            s = den > 1e-8f ? C((b * f - c * e) / den) : 0.5f;
            t = (b * s + f) / e;
            if (t < 0.0f) { t = 0.0f; s = C(-c / a); }
            else if (t > 1.0f) { t = 1.0f; s = C((b - c) / a); }
        }
    }
    float d[3];
    for (int k = 0; k < 3; ++k) { c1[k] = p1[k] + d1[k] * s; c2[k] = p2[k] + d2[k] * t; d[k] = c1[k] - c2[k]; }
    return Len(d);
}

// One oh_ box (centre, long and second half-axis; its third half-axis is not in the table = a plate) as capsules side by side. Appends.
inline int BoxCaps(const float c[3], const float l[3], const float w[3], Cap* out, int n, int max)
{
    const float* lg = l;
    const float* sh = w;
    if (Len(w) > Len(l)) { lg = w; sh = l; }
    const float hl = Len(lg), hw = Len(sh);
    if (!std::isfinite(hl) || !std::isfinite(hw) || hl < 1.0e-4f || !Fin(c, 3)) { return n; }
    const float r = std::fmax(kMinRadiusM, std::fmin(0.012f, hw));
    const float span = std::fmax(0.0f, hw - r);            // the outermost capsules end at the plate's edge
    const float cut = hl > r ? (hl - r) / hl : 0.0f;       // the round ends stay inside the box
    const int k = span < 0.004f ? 1 : 1 + static_cast<int>(std::ceil(2.0f * span / kPlateGapM));
    for (int i = 0; i < k && n < max; ++i) {
        const float o = k == 1 ? 0.0f : (-1.0f + 2.0f * i / (k - 1)) * span / hw;
        Cap& x = out[n++];
        x.r = r;
        for (int j = 0; j < 3; ++j) {
            const float m = c[j] + sh[j] * o;
            x.a[j] = m - lg[j] * cut;
            x.b[j] = m + lg[j] * cut;
        }
    }
    return n;
}

// A whole box (lo hi in any frame; the caller turns the ends) as capsules along its longest side, side by side across the next: a gun's
// receiver, a shaft, a rough box. Rounded ends stay inside; a thick box's corners are rounded by up to r. Appends.
constexpr float kMaxBoxR = 0.05f;
inline int BlockCaps(const float lo[3], const float hi[3], Cap* out, int n, int max)
{
    float h[3], c[3];
    for (int k = 0; k < 3; ++k) { h[k] = 0.5f * (hi[k] - lo[k]); c[k] = 0.5f * (hi[k] + lo[k]); if (!std::isfinite(h[k]) || !(h[k] >= 0.0f)) { return n; } }
    int L = 0, T = 0;
    for (int k = 1; k < 3; ++k) { if (h[k] > h[L]) { L = k; } }
    T = (L + 1) % 3;
    if (h[(L + 2) % 3] < h[T]) { T = (L + 2) % 3; }
    const int W = 3 - L - T;
    const float r = std::fmin(kMaxBoxR, std::fmax(kMinRadiusM, h[T]));
    const float span = std::fmax(0.0f, h[W] - r), half = std::fmax(0.0f, h[L] - r);
    const int m = span < 0.004f ? 1 : 1 + static_cast<int>(std::ceil(2.0f * span / std::fmax(kPlateGapM, 2.0f * r)));
    for (int i = 0; i < m && n < max; ++i) {
        Cap& x = out[n++];
        x.r = r;
        for (int k = 0; k < 3; ++k) { x.a[k] = x.b[k] = c[k]; }
        x.a[L] -= half; x.b[L] += half;
        const float o = m == 1 ? 0.0f : (-1.0f + 2.0f * i / (m - 1)) * span;
        x.a[W] += o; x.b[W] += o;
    }
    return n;
}

// The bodies' ball shapes leave holes a blade fits through (the neck, the shoulders, the waist): the same shapes joined, nothing new
// measured. idx = the shapes' places in s by bone name order {pelvis, spine1, spine3, head, l_upperarm, r_upperarm}, -1 = not posed.
inline int AddLinks(const int idx[6], Shape* s, int n, int max)
{
    auto link = [&](const float p[3], const float p0[3], const float q[3], const float q0[3], float r, int bone, int id) {
        if (n >= max) { return; }
        Shape& x = s[n++];
        x.id = id; x.bone = bone; x.r = r; x.fresh = s[0].fresh;
        for (int k = 0; k < 3; ++k) { x.a[k] = p[k]; x.b[k] = q[k]; x.a0[k] = p0[k]; x.b0[k] = q0[k]; }
    };
    auto ok = [&](int i) { return idx[i] >= 0; };
    for (int i = 0; i < 2; ++i) {
        if (ok(i) && ok(i + 1)) {
            const Shape a = s[idx[i]], b = s[idx[i + 1]];
            link(a.a, a.a0, b.a, b.a0, std::fmin(a.r, b.r) * 0.95f, b.bone, b.id);
        }
    }
    if (ok(2) && ok(3)) { const Shape a = s[idx[2]], b = s[idx[3]]; link(a.a, a.a0, b.a, b.a0, 0.45f * b.r, b.bone, b.id); }
    for (int i = 4; i < 6; ++i) {   // the chest to the arm's nearer end = the shoulder
        if (!ok(2) || !ok(i)) { continue; }
        const Shape a = s[idx[2]], b = s[idx[i]];
        float da[3], db[3];
        Sub(b.a, a.a, da); Sub(b.b, a.a, db);
        const bool first = Len(da) <= Len(db);
        link(a.a, a.a0, first ? b.a : b.b, first ? b.a0 : b.b0, b.r, b.bone, b.id);
    }
    return n;
}

struct Contact { bool on; int id, bone; float p[3], n[3]; int cap; float pen; };   // p on the body's surface, n out of the body
struct State {
    bool  on;
    Pose  drawn;             // where the weapon was drawn last (the follower)
    Pose  real;              // where the hand had it then
    Pair  pair[kMaxPairs];
    int   nPair;
    bool  slide;             // M7: on its way round a body
    int   look, stuck;       // updates until the next look for a side; updates without getting on
    float cut;               // how far its cut was paid for at the last update: while that grows it goes on through the limb, not round it
    float side[3], left;     // that side (world, unit) and how far it still has to go
};
struct Out {
    float corr[3];           // drawn - real
    Contact c;               // the deepest contact of this update (on = something holds the weapon or is touched)
    bool reset, slid;        // slid = it is being led round a body
    float leftIn;            // how deep the weapon still is inside a body (a start inside, a thrust let in, squeezed)
    int steps;
};
// A thrust the tip model lets in: contacts at this point whose surface faces the axis give way up to depth. on = false: none.
struct Entry { bool on; float tip[3], axis[3]; float depth; };   // Holder frame

inline void CapWorld(const Pose& x, const Cap& c, float a[3], float b[3])
{
    Rot(x.q, c.a, a); Rot(x.q, c.b, b);
    for (int k = 0; k < 3; ++k) { a[k] += x.p[k]; b[k] += x.p[k]; }
}
inline float Deepest(const Pose& x, const Cap* cap, int nc, const Shape* sh, int ns, const State& s, float t, Contact* out, float* raw)
{
    float best = -1.0e9f;
    *raw = -1.0e9f;
    for (int i = 0; i < nc; ++i) {
        float a[3], b[3];
        CapWorld(x, cap[i], a, b);
        for (int j = 0; j < ns; ++j) {
            float sa[3], sb[3], c1[3], c2[3], d[3];
            for (int k = 0; k < 3; ++k) { sa[k] = sh[j].a0[k] + (sh[j].a[k] - sh[j].a0[k]) * t; sb[k] = sh[j].b0[k] + (sh[j].b[k] - sh[j].b0[k]) * t; }
            const float dist = SegSeg(a, b, sa, sb, c1, c2);
            const float pen = cap[i].r + sh[j].r - dist;
            if (pen > *raw) { *raw = pen; }
            float allow = 0.0f;
            for (int k = 0; k < s.nPair; ++k) { if (s.pair[k].id == sh[j].id && s.pair[k].bone == sh[j].bone) { allow = s.pair[k].allow; break; } }
            if (pen - allow <= best) { continue; }
            best = pen - allow;
            out->id = sh[j].id; out->bone = sh[j].bone; out->cap = i; out->pen = best;
            Sub(c1, c2, d);
            if (dist > 1.0e-5f) { for (int k = 0; k < 3; ++k) { out->n[k] = d[k] / dist; } }
            else { out->n[0] = 0.0f; out->n[1] = 1.0f; out->n[2] = 0.0f; }
            for (int k = 0; k < 3; ++k) { out->p[k] = c2[k] + out->n[k] * sh[j].r; }
        }
    }
    return best;
}
// what the weapon is inside of at this pose becomes allowed (freshOnly: the shapes seen for the first time - a body that just fell)
inline void AllowHere(State& s, const Pose& x, const Cap* cap, int nc, const Shape* sh, int ns, bool freshOnly)
{
    for (int j = 0; j < ns; ++j) {
        if (freshOnly && !sh[j].fresh) { continue; }
        float pen = 0.0f;
        for (int i = 0; i < nc; ++i) {
            float a[3], b[3], c1[3], c2[3];
            CapWorld(x, cap[i], a, b);
            pen = std::fmax(pen, cap[i].r + sh[j].r - SegSeg(a, b, sh[j].a, sh[j].b, c1, c2));
        }
        if (pen <= 0.0f) { continue; }
        int k = 0;
        while (k < s.nPair && !(s.pair[k].id == sh[j].id && s.pair[k].bone == sh[j].bone)) { ++k; }
        if (k == s.nPair) { if (s.nPair >= kMaxPairs) { continue; } s.pair[s.nPair++] = Pair{ sh[j].id, sh[j].bone, 0.0f }; }
        s.pair[k].allow = std::fmax(s.pair[k].allow, pen);
    }
}

// L4: does the weapon stand in any of these at this pose? -1 = none, else which shape.
inline int StandsIn(const Pose& x, const Cap* cap, int nc, const Shape* sh, int ns)
{
    for (int j = 0; j < ns; ++j) {
        for (int i = 0; i < nc; ++i) {
            float a[3], b[3], c1[3], c2[3];
            CapWorld(x, cap[i], a, b);
            if (SegSeg(a, b, sh[j].a, sh[j].b, c1, c2) < cap[i].r + sh[j].r) { return j; }
        }
    }
    return -1;
}
// L3: a bare hand (the line a-b, radius r) from where it was to where it is, the bodies moving along: the first shape it meets, -1 = none.
constexpr float kFistStepM = 0.03f;
inline int SweepTouch(const float a0[3], const float b0[3], const float a1[3], const float b1[3], float r, const Shape* sh, int ns, float* at = nullptr)
{   // at = the place on that shape's surface
    float d[3];
    Sub(a1, a0, d);
    float way = Len(d);
    Sub(b1, b0, d);
    way = std::fmax(way, Len(d));
    const int n = static_cast<int>(std::fmin(static_cast<float>(kMaxSteps), std::fmax(1.0f, std::ceil(way / kFistStepM))));
    for (int i = 1; i <= n; ++i) {
        const float t = static_cast<float>(i) / n;
        float a[3], b[3];
        for (int k = 0; k < 3; ++k) { a[k] = a0[k] + (a1[k] - a0[k]) * t; b[k] = b0[k] + (b1[k] - b0[k]) * t; }
        for (int j = 0; j < ns; ++j) {
            float sa[3], sb[3], c1[3], c2[3];
            for (int k = 0; k < 3; ++k) { sa[k] = sh[j].a0[k] + (sh[j].a[k] - sh[j].a0[k]) * t; sb[k] = sh[j].b0[k] + (sh[j].b[k] - sh[j].b0[k]) * t; }
            const float d = SegSeg(a, b, sa, sb, c1, c2);
            if (d < r + sh[j].r) {
                for (int k = 0; k < 3 && at; ++k) { at[k] = c2[k] + (d > 1e-4f ? (c1[k] - c2[k]) / d * std::fmin(d, sh[j].r) : 0.0f); }
                return j;
            }
        }
    }
    return -1;
}

// F1 (plan section 11): one contact of a bare hand with an enemy is one hit, until the hand has been clear of that enemy.
constexpr float kPunchMps = 2.5f;        // slower is a touch. It spends nothing: a hand that lies on someone can still strike
constexpr float kFistClearM = 0.05f;     // clear = this far off the skin ..
constexpr unsigned long long kFistClearMs = 150;   // .. for this long
constexpr float kSlapShare = 0.02f, kSlapStumbleMps = 4.0f;
struct FistContacts {
    struct One { int id = -1; unsigned long long at = 0; bool on = false, spent = false; } c[4];
    void Near(int id, unsigned long long now)      // the hand is at this enemy now
    {
        One* s = &c[0];
        for (One& o : c) { if (o.on && now - o.at > kFistClearMs) { o = One{}; } }
        for (One& o : c) { if (o.on && o.id == id) { o.at = now; return; } if (!o.on && s->on) { s = &o; } else if (o.on && s->on && o.at < s->at) { s = &o; } }
        *s = One{ id, now, true, false };
    }
    // It touches this enemy at mps, the first moment of it or moving in. True = this is the contact's one hit.
    bool Strike(int id, float mps, bool movingIn, unsigned long long now)
    {
        Near(id, now);
        for (One& o : c) {
            if (!o.on || o.id != id) { continue; }
            if (o.spent || !(mps >= kPunchMps) || !movingIn) { return false; }
            o.spent = true;
            return true;
        }
        return false;
    }
};
// An open hand: next to nothing, never the last bit of health (health < 0 = not known: nothing), one hard slap in four makes it stumble.
struct Slap { float damage = 0.0f; bool stumble = false; };
inline Slap SlapOf(float punch, float health, float mps, unsigned roll)
{
    Slap s;
    s.damage = std::fmax(0.0f, std::fmin(punch * kSlapShare, health - 1.0f));
    if (!std::isfinite(s.damage)) { s.damage = 0.0f; }
    s.stumble = mps >= kSlapStumbleMps && roll % 4 == 0;
    return s;
}

// M7: how far the weapon at x has to go along u until nothing lies between it and the same weapon L further along w. > kSlideMaxM = too far.
inline float ClearBy(const Pose& x, const float u[3], const float w[3], float L, const Cap* cap, int nc, const Shape* sh, int ns, float most = kSlideMaxM)
{
    float d = 0.0f;
    for (int it = 0; it < 60 && d <= most; ++it) {
        float pen = 0.0f;
        for (int i = 0; i < nc; ++i) {
            float a[3], b[3];
            CapWorld(x, cap[i], a, b);
            const float wa = Dot(a, w), wb = Dot(b, w);
            for (int k = 0; k < 3; ++k) { a[k] += u[k] * d - w[k] * wa; b[k] += u[k] * d - w[k] * wb; }   // seen along w
            for (int j = 0; j < ns; ++j) {
                const float sa = Dot(sh[j].a, w), sb = Dot(sh[j].b, w), R = cap[i].r + sh[j].r;
                if (std::fmax(sa, sb) + R < std::fmin(wa, wb) || std::fmin(sa, sb) - R > std::fmax(wa, wb) + L) { continue; }   // behind it, or beyond the hand
                float p[3], q[3], c1[3], c2[3];
                for (int k = 0; k < 3; ++k) { p[k] = sh[j].a[k] - w[k] * sa; q[k] = sh[j].b[k] - w[k] * sb; }
                pen = std::fmax(pen, R - SegSeg(a, b, p, q, c1, c2));
            }
        }
        if (pen <= 1.0e-4f) { return d; }
        d += std::fmax(pen, 0.01f);
    }
    return kSlideMaxM + 1.0f;
}
// The side to slide off on: sets s.side / s.left. False = none. The side it is on already stays unless another one is 10 cm shorter.
inline bool FindSide(State& s, const Pose& x, const float w[3], float L, const Cap* cap, int nc, const Shape* sh, int ns)
{
    float e1[3] = {}, e2[3], best = kSlideMaxM;
    bool found = false;
    if (s.slide) {
        const float in = Dot(s.side, w);
        for (int k = 0; k < 3; ++k) { e1[k] = s.side[k] - w[k] * in; }
    }
    if (Len(e1) < 0.3f) { const int m = std::fabs(w[1]) < 0.8f ? 1 : 0; for (int k = 0; k < 3; ++k) { e1[k] = (k == m ? 1.0f : 0.0f) - w[m] * w[k]; } }
    const float l = Len(e1);
    for (float& c : e1) { c /= l; }
    e2[0] = w[1] * e1[2] - w[2] * e1[1]; e2[1] = w[2] * e1[0] - w[0] * e1[2]; e2[2] = w[0] * e1[1] - w[1] * e1[0];
    for (int i = 0; i < kSlideDirs; ++i) {
        const float a = 6.2831853f * i / kSlideDirs, c = std::cos(a), n = std::sin(a);
        float u[3];
        for (int k = 0; k < 3; ++k) { u[k] = e1[k] * c + e2[k] * n; }
        const float by = ClearBy(x, u, w, L, cap, nc, sh, ns, best);
        if (by > best) { continue; }
        found = true;
        s.left = by;
        best = i == 0 && s.slide ? by - 0.10f : by;
        for (int k = 0; k < 3; ++k) { s.side[k] = u[k]; }
    }
    return found;
}

// W2: a blade in the flesh - contacts with this limb give way up to allow (weaponcut_logic.h pays for it).
struct Let { int id, bone; float allow; };
inline Out Step(State& s, const Pose& real, const Cap* cap, int nc, const Shape* sh, int ns, const Entry& e, float dt, const Let* let = nullptr, int nLet = 0)
{
    Out o{};
    if (!(dt > 0.0f) || dt > 0.25f) { dt = 0.014f; }
    float jump[3] = {};
    if (s.on) { Sub(real.p, s.real.p, jump); }
    float back0[3] = {};
    if (s.on) { Sub(s.drawn.p, s.real.p, back0); }
    if (!s.on || Len(jump) > std::fmax(Len(back0) > 0.01f ? kHeldJumpM : kJumpM, kJumpMps * dt)) {
        s = State{};
        s.on = true;
        s.real = s.drawn = real;
        AllowHere(s, real, cap, nc, sh, ns, false);
        for (int k = 0; k < s.nPair; ++k) { o.leftIn = std::fmax(o.leftIn, s.pair[k].allow); }
        o.reset = true;
        return o;
    }
    // what may still be inside is let out
    for (int k = 0; k < s.nPair;) {
        s.pair[k].allow -= kLetOutMps * dt;
        if (s.pair[k].allow <= 0.0f) { s.pair[k] = s.pair[--s.nPair]; } else { ++k; }
    }
    AllowHere(s, s.drawn, cap, nc, sh, ns, true);
    // the goal: the hand, less what is left of the hold-back (it closes at kCatchUpMps, so a blade that slipped off does not jump)
    float was[3];
    Sub(s.drawn.p, s.real.p, was);
    const float wl = Len(was);
    const float keep = wl > kCatchUpMps * dt ? 1.0f - kCatchUpMps * dt / wl : 0.0f;
    float goal[3];
    for (int k = 0; k < 3; ++k) { goal[k] = real.p[k] + was[k] * keep; }
    float paid = 0.0f;
    for (int l = 0; l < nLet; ++l) { paid += let[l].allow; }
    const bool cuts = paid > s.cut + 1.0e-4f;
    s.cut = paid;
    float to[3];
    Sub(real.p, s.drawn.p, to);
    const float L = Len(to);
    Pose beyond = real;
    // wl = it was held back that far already: the way of a fast swing itself is no hold-back
    if (ns > 0 && !cuts && std::fmin(L, wl) > (s.slide ? kSlideEndM : kSlideAtM) && StandsIn(beyond, cap, nc, sh, ns) < 0) {
        Pose here = real;
        for (int k = 0; k < 3; ++k) { here.p[k] = s.drawn.p[k]; to[k] /= L; }
        const float none[3] = {};
        if (ClearBy(here, none, to, L, cap, nc, sh, ns, 0.0f) <= 0.0f) { s.slide = false; s.look = s.stuck = 0; }   // nothing between it and the hand any more
        else {
            if (--s.look <= 0) { s.slide = FindSide(s, here, to, L, cap, nc, sh, ns); s.look = s.slide ? kSlideLook : 4 * kSlideLook; }
            if (s.slide) {
                const float mv = std::fmin(s.left + 0.01f, kSlideMps * dt);
                const float off = s.stuck > 3 ? kSlideMps * dt : 0.0f;   // caught in a corner: away from the body too
                for (int k = 0; k < 3; ++k) { goal[k] = s.drawn.p[k] + s.side[k] * mv - to[k] * off; }
                o.slid = true;
            }
        }
    } else { s.slide = false; s.look = s.stuck = 0; }
    // the longest way of any point: the goal's + the turn's + the bodies' own (summed: they can all go against each other)
    float way[3];
    Sub(goal, s.drawn.p, way);
    float go = Len(way);
    float turn = 0.0f, theirs = 0.0f;
    Pose t0 = s.drawn, t1 = real;
    for (int k = 0; k < 3; ++k) { t0.p[k] = t1.p[k] = 0.0f; }
    for (int i = 0; i < nc; ++i) {
        float a0[3], b0[3], a1[3], b1[3], d[3];
        CapWorld(t0, cap[i], a0, b0);
        CapWorld(t1, cap[i], a1, b1);
        Sub(a1, a0, d); turn = std::fmax(turn, Len(d));
        Sub(b1, b0, d); turn = std::fmax(turn, Len(d));
    }
    for (int j = 0; j < ns; ++j) {
        float d[3];
        Sub(sh[j].a, sh[j].a0, d); theirs = std::fmax(theirs, Len(d));
        Sub(sh[j].b, sh[j].b0, d); theirs = std::fmax(theirs, Len(d));
    }
    const float far = go + turn + theirs;
    int steps = static_cast<int>(std::ceil(far / (nLet > 0 ? kLetStepM : kStepM)));
    steps = steps < 1 ? 1 : steps > kMaxSteps ? kMaxSteps : steps;
    o.steps = steps;
    // more than that many looks can cover: it goes as far as they reach, the rest next time. Longer steps would carry it over a limb
    if (ns > 0) { go = std::fmin(go, std::fmax(0.0f, (nLet > 0 ? kLetStepM : kStepM) * steps - turn - theirs)); }
    Pose x = s.drawn;
    float deepest = -1.0f;
    for (int i = 1; i <= steps; ++i) {
        const float t = static_cast<float>(i) / steps;
        const float share = 1.0f / (steps - i + 1);        // of the way still to go, from where the pushes left it
        Nlerp(s.drawn.q, real.q, t, x.q);
        Sub(goal, x.p, way);
        const float left = Len(way);
        const float mv = std::fmin(left * share, go / steps);   // a blade pushed back gets no longer step: that is how limbs are skipped
        if (left > 1.0e-7f) { for (int k = 0; k < 3; ++k) { x.p[k] += way[k] * mv / left; } }
        for (int it = 0; it < kPushIters; ++it) {
            Contact c{};
            float raw = 0.0f;
            const float pen = Deepest(x, cap, nc, sh, ns, s, t, &c, &raw);
            if (pen <= 1.0e-5f) { break; }
            bool gave = false;
            for (int l = 0; l < nLet && !gave; ++l) {
                if (let[l].id != c.id || let[l].bone != c.bone) { continue; }
                int k = 0;
                while (k < s.nPair && !(s.pair[k].id == c.id && s.pair[k].bone == c.bone)) { ++k; }
                const float had = k < s.nPair ? s.pair[k].allow : 0.0f;
                if (had + 1.0e-4f >= let[l].allow || (k == s.nPair && s.nPair >= kMaxPairs)) { break; }
                if (k == s.nPair) { s.pair[s.nPair++] = Pair{ c.id, c.bone, 0.0f }; }
                s.pair[k].allow = let[l].allow;
                gave = true;
            }
            if (gave) { continue; }
            if (e.on) {                                    // a thrust the tip model lets in: this bone gives way, up to its depth
                float tp[3], ax[3], d[3];
                Rot(x.q, e.tip, tp); Rot(x.q, e.axis, ax);
                for (int k = 0; k < 3; ++k) { d[k] = tp[k] + x.p[k] - c.p[k]; }
                int k = 0;
                while (k < s.nPair && !(s.pair[k].id == c.id && s.pair[k].bone == c.bone)) { ++k; }
                const float had = k < s.nPair ? s.pair[k].allow : 0.0f;
                if (Dot(ax, c.n) < -0.35f && Len(d) < e.depth + 0.12f && had + pen <= e.depth && (k < s.nPair || s.nPair < kMaxPairs)) {
                    if (k == s.nPair) { s.pair[s.nPair++] = Pair{ c.id, c.bone, 0.0f }; }
                    s.pair[k].allow = had + pen + 1.0e-4f;
                    continue;
                }
            }
            for (int k = 0; k < 3; ++k) { x.p[k] += c.n[k] * (pen + 1.0e-4f); }
            if (pen > deepest) { deepest = pen; o.c = c; o.c.on = true; }
        }
    }
    float back[3];
    Sub(x.p, real.p, back);
    Contact cc{};
    float raw = 0.0f;
    if (ns > 0 && nc > 0) { Deepest(x, cap, nc, sh, ns, s, 1.0f, &cc, &raw); }
    if (o.slid) {
        float went[3];
        Sub(x.p, s.drawn.p, went);
        const float on = Dot(went, s.side);
        s.left = std::fmax(0.0f, s.left - on);
        s.stuck = on < 0.25f * kSlideMps * dt && s.left > 0.0f ? s.stuck + 1 : 0;
    }
    o.leftIn = raw > 0.0f ? raw : 0.0f;
    // the pairs never allow more than the weapon is in now: once out, it stays out
    for (int k = 0; k < s.nPair;) {
        float in = 0.0f;
        for (int j = 0; j < ns; ++j) {
            if (sh[j].id != s.pair[k].id || sh[j].bone != s.pair[k].bone) { continue; }
            for (int i = 0; i < nc; ++i) {
                float a[3], b[3], c1[3], c2[3];
                CapWorld(x, cap[i], a, b);
                in = std::fmax(in, cap[i].r + sh[j].r - SegSeg(a, b, sh[j].a, sh[j].b, c1, c2));
            }
        }
        if (in <= 0.0f) { s.pair[k] = s.pair[--s.nPair]; } else { s.pair[k].allow = std::fmin(s.pair[k].allow, in); ++k; }
    }
    if (!Fin(x.p, 3) || !Fin(x.q, 4)) { s = State{}; return Out{}; }
    for (int k = 0; k < 3; ++k) { o.corr[k] = back[k]; }
    s.drawn = x;
    s.real = real;
    return o;
}

// ---- HIT3 (measured only): how near a stroke came to somebody it did not touch ----
constexpr float kStrokeOnMps = 4.0f, kStrokeOffMps = 2.0f, kStrokeWayM = 0.25f;   // of the weapon's farthest point
constexpr float kNearLookM = 0.04f, kNearMostM = 0.35f, kCameNearerM = 0.02f;
constexpr int   kNearLooks = 10;
constexpr unsigned long long kStrokeMaxMs = 800, kAfterMs = 250;   // a stroke begun this soon after a touch is the way back out of it
struct Stroke {
    bool  on, skip, touched, wall;
    unsigned long long at, nearAt;
    float dir[3], peak, way;
    float gap0, gap;               // at its first look; the least (kNearMostM = nobody that near)
    int   id, bone;
};
enum class Ended : int { No = 0, Dropped, Touched, Nobody, Near };
// One update: v = the far point's speed (known), touch = the weapon is at a body now, since = ms since it last was (before this stroke).
inline Ended StrokeStep(Stroke& s, bool known, const float v[3], bool touch, unsigned long long since, float dt, unsigned long long now)
{
    const float sp = known ? Len(v) : 0.0f;
    if (!s.on) {
        if (!known || sp < kStrokeOnMps) { return Ended::No; }
        s = Stroke{};
        s.on = true;
        s.at = s.nearAt = now;
        s.skip = touch || since < kAfterMs;
        s.gap0 = s.gap = kNearMostM;
        s.id = s.bone = -1;
    }
    const bool turned = known && s.peak > 0.0f && Dot(v, s.dir) < 0.0f;
    if (known && !turned && sp >= kStrokeOffMps && now - s.at < kStrokeMaxMs) {
        if (sp > s.peak) { s.peak = sp; for (int k = 0; k < 3; ++k) { s.dir[k] = v[k]; } }
        s.way += sp * dt;
        s.touched = s.touched || touch;
        return Ended::No;
    }
    s.on = false;
    if (!known || s.skip || s.way < kStrokeWayM) { return Ended::Dropped; }
    if (s.touched || touch) { return Ended::Touched; }
    if (s.gap >= kNearMostM) { return Ended::Nobody; }
    return s.gap < s.gap0 - kCameNearerM ? Ended::Near : Ended::Dropped;   // it only went away from him: a wind-up
}
// The least gap between the weapon on its way from p0 to p1 and these shapes (moving along); only less than `best` counts. *which = the shape.
inline float NearGap(const Pose& p0, const Pose& p1, const Cap* cap, int nc, const Shape* sh, int ns, float best, int* which)
{
    float way = 0.0f, reach = 0.0f;
    for (int i = 0; i < nc; ++i) {
        float a0[3], b0[3], a1[3], b1[3], d[3];
        CapWorld(p0, cap[i], a0, b0); CapWorld(p1, cap[i], a1, b1);
        Sub(a1, a0, d); way = std::fmax(way, Len(d));
        Sub(b1, b0, d); way = std::fmax(way, Len(d));
        reach = std::fmax(reach, std::fmax(Len(cap[i].a), Len(cap[i].b)) + cap[i].r);
    }
    const int n = static_cast<int>(std::fmin(static_cast<float>(kNearLooks), std::fmax(1.0f, std::ceil(way / kNearLookM))));
    for (int l = 1; l <= n; ++l) {
        const float t = static_cast<float>(l) / n;
        Pose x;
        Nlerp(p0.q, p1.q, t, x.q);
        for (int k = 0; k < 3; ++k) { x.p[k] = p0.p[k] + (p1.p[k] - p0.p[k]) * t; }
        for (int j = 0; j < ns; ++j) {
            float sa[3], sb[3], c1[3], c2[3];
            for (int k = 0; k < 3; ++k) { sa[k] = sh[j].a0[k] + (sh[j].a[k] - sh[j].a0[k]) * t; sb[k] = sh[j].b0[k] + (sh[j].b[k] - sh[j].b0[k]) * t; }
            if (SegSeg(x.p, x.p, sa, sb, c1, c2) - sh[j].r - reach >= best) { continue; }
            for (int i = 0; i < nc; ++i) {
                float a[3], b[3];
                CapWorld(x, cap[i], a, b);
                const float g = std::fmax(0.0f, SegSeg(a, b, sa, sb, c1, c2) - cap[i].r - sh[j].r);
                if (g < best) { best = g; *which = j; }
            }
        }
    }
    return best;
}

}  // namespace wbody
