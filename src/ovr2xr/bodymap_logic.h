// bodymap_logic.h - B1: the [BODYMAP] alignment probe's maths (docs/plans/2026-12-14-physics-joints-holds-skeletons.md 6.2). Engine-free.
// For one body part of one zombie it compares the four layers, all expressed in that part's BONE frame (the mesh element's world
// matrix, the frame a stuck arrow keeps its point in - B0 research 1.2):
//   1 SKIN    - the element's own extents box (GetElementExtentsLocal: min / max in the element frame; UNVERIFIED that it is the skinned
//               vertices around that bone - B1's log is what tells),
//   2 BONE    - the element frame's origin (the joint) and axes,
//   3 BODY    - the ragdoll body that drives the bone (its centre of mass),
//   4 HITBOX  - the collision geoms on that body (sphere / capsule / box, as bodygrab reads them).
// Plus the flesh depth: how far the skin box reaches from the bone's long axis. The runtime (physbody.cpp) reads the engine and logs;
// everything here is plain maths. Tests: tests/bodymap_logic_test.cpp.
#pragma once
#include <cmath>

namespace bodymap {

constexpr float kOffM = 0.03f;   // Jay / plan 6.2: any layer more than ~3 cm off another is NAMED

// The engine's mtx34 as GetElementWorldMatrix returns it: 3 rows of 4, the translation in m[3], m[7], m[11] (read from gamedll
// +ECF3E7: world = row . (x, y, z, 1)). The 3x3 may carry a scale; ToLocal inverts the full 3x3.
struct Mtx34 { float m[12]; };

inline void ToWorld(const Mtx34& a, const float l[3], float w[3])
{
    for (int r = 0; r < 3; ++r) { w[r] = a.m[r * 4] * l[0] + a.m[r * 4 + 1] * l[1] + a.m[r * 4 + 2] * l[2] + a.m[r * 4 + 3]; }
}
// The world point p in the frame of a (false = a singular matrix).
inline bool ToLocal(const Mtx34& a, const float p[3], float l[3])
{
    const float* m = a.m;
    const float d[3] = { p[0] - m[3], p[1] - m[7], p[2] - m[11] };
    const float c00 = m[5] * m[10] - m[6] * m[9], c01 = m[6] * m[8] - m[4] * m[10], c02 = m[4] * m[9] - m[5] * m[8];
    const float det = m[0] * c00 + m[1] * c01 + m[2] * c02;
    if (!(std::fabs(det) > 1.0e-9f) || !std::isfinite(det)) { return false; }
    const float inv = 1.0f / det;
    // inverse = adjugate / det (row-major), applied to d
    const float i00 = c00 * inv, i01 = (m[2] * m[9] - m[1] * m[10]) * inv, i02 = (m[1] * m[6] - m[2] * m[5]) * inv;
    const float i10 = c01 * inv, i11 = (m[0] * m[10] - m[2] * m[8]) * inv, i12 = (m[2] * m[4] - m[0] * m[6]) * inv;
    const float i20 = c02 * inv, i21 = (m[1] * m[8] - m[0] * m[9]) * inv, i22 = (m[0] * m[5] - m[1] * m[4]) * inv;
    l[0] = i00 * d[0] + i01 * d[1] + i02 * d[2];
    l[1] = i10 * d[0] + i11 * d[1] + i12 * d[2];
    l[2] = i20 * d[0] + i21 * d[1] + i22 * d[2];
    return std::isfinite(l[0]) && std::isfinite(l[1]) && std::isfinite(l[2]);
}
inline float Dist(const float a[3], const float b[3])
{
    const float d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
    return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

// ---- layer 1: the element box ----
struct Box {
    bool ok;          // a real box: finite, min <= max, not all zero, every side under 3 m
    float c[3];       // its centre in the bone frame
    float half[3];    // half sides
    int longAxis;     // 0..2, the longest side = the bone's long axis (a limb)
    float flesh;      // flesh depth: the mean of the two shorter half sides (bone axis to skin, if the bone runs through the middle)
    float offAxis;    // how far the box centre sits off the bone's long axis (0 = the bone runs through the middle of the flesh)
};
inline Box BoxFrom(const float mn[3], const float mx[3])
{
    Box b{};
    float sum = 0.0f;
    for (int k = 0; k < 3; ++k) {
        if (!std::isfinite(mn[k]) || !std::isfinite(mx[k]) || mx[k] < mn[k] || mx[k] - mn[k] > 3.0f) { return b; }
        b.c[k] = 0.5f * (mn[k] + mx[k]);
        b.half[k] = 0.5f * (mx[k] - mn[k]);
        sum += b.half[k];
    }
    if (!(sum > 1.0e-4f)) { return b; }
    b.ok = true;
    b.longAxis = b.half[0] >= b.half[1] && b.half[0] >= b.half[2] ? 0 : (b.half[1] >= b.half[2] ? 1 : 2);
    const int a1 = (b.longAxis + 1) % 3, a2 = (b.longAxis + 2) % 3;
    b.flesh = 0.5f * (b.half[a1] + b.half[a2]);
    b.offAxis = std::sqrt(b.c[a1] * b.c[a1] + b.c[a2] * b.c[a2]);
    return b;
}

// ---- layer 4: a hitbox's size, comparable to the box (bodygrab's fields: sphere r; capsule r, length between the cap centres;
// box full sides) ----
enum class Shape { None = 0, Sphere = 1, Capsule = 2, Box = 3 };
struct HitSize { float thick; float len; };   // thick = its half width across the long axis; len = its full length along it
inline HitSize HitSizeOf(int shape, const float prm[3])
{
    HitSize h{ 0.0f, 0.0f };
    if (shape == static_cast<int>(Shape::Sphere)) { h.thick = prm[0]; h.len = 2.0f * prm[0]; }
    else if (shape == static_cast<int>(Shape::Capsule)) { h.thick = prm[0]; h.len = prm[1] + 2.0f * prm[0]; }
    else if (shape == static_cast<int>(Shape::Box)) {
        float s[3] = { prm[0], prm[1], prm[2] };
        // sort descending: the longest is the length, the two others the width
        for (int i = 0; i < 2; ++i) { for (int j = 0; j < 2 - i; ++j) { if (s[j] < s[j + 1]) { const float t = s[j]; s[j] = s[j + 1]; s[j + 1] = t; } } }
        h.len = s[0];
        h.thick = 0.25f * (s[1] + s[2]);
    }
    return h;
}

// ---- one body part, four layers ----
struct PartIn {
    Mtx34 bone;            // the element's world matrix
    bool hasBox;
    float boxMin[3], boxMax[3];   // element-local extents
    bool hasBody;
    float body[3];         // the ragdoll body's world centre
    int hitShape;          // 0 = no hitbox on that body
    float hitC[3];         // the hitbox's world centre
    float hitPrm[3];
};
struct PartOut {
    bool ok;               // the bone frame inverted
    float scale[3];        // the bone frame's axis lengths: every local number below is multiplied back by them (metres)
    Box box;               // layer 1 in the bone frame
    bool hasBody, hasHit;
    float body[3];         // layer 3 in the bone frame
    float hit[3];          // layer 4 in the bone frame
    HitSize hs;
    // distances between the layers' centres, metres (-1 = a layer missing)
    float skinBody, skinHit, bodyHit;
    // size: hitbox half width - flesh depth (+ = the hitbox is fatter than the flesh), hitbox length - box length (-1e9 = n/a)
    float thickDiff, lenDiff;
    int named;             // how many pairs exceed kOffM (the B1 pass line names them)
};
inline PartOut Compare(const PartIn& in)
{
    PartOut o{};
    o.skinBody = o.skinHit = o.bodyHit = -1.0f;
    o.thickDiff = o.lenDiff = -1.0e9f;
    float probe[3];
    const float origin[3] = { in.bone.m[3], in.bone.m[7], in.bone.m[11] };
    o.ok = ToLocal(in.bone, origin, probe);
    if (!o.ok) { return o; }
    // the element matrix may carry a scale (the arrow stick compensates one, gamedll +ECF939): bone-frame axes, metre lengths
    for (int k = 0; k < 3; ++k) {
        const float* m = in.bone.m;
        o.scale[k] = std::sqrt(m[k] * m[k] + m[4 + k] * m[4 + k] + m[8 + k] * m[8 + k]);
    }
    auto toM = [&](float v[3]) { for (int k = 0; k < 3; ++k) { v[k] *= o.scale[k]; } };
    if (in.hasBox) {
        float mn[3] = { in.boxMin[0], in.boxMin[1], in.boxMin[2] }, mx[3] = { in.boxMax[0], in.boxMax[1], in.boxMax[2] };
        toM(mn);
        toM(mx);
        o.box = BoxFrom(mn, mx);
    }
    o.hasBody = in.hasBody && ToLocal(in.bone, in.body, o.body);
    if (o.hasBody) { toM(o.body); }
    o.hasHit = in.hitShape > 0 && ToLocal(in.bone, in.hitC, o.hit);
    if (o.hasHit) { toM(o.hit); }
    if (o.hasHit) { o.hs = HitSizeOf(in.hitShape, in.hitPrm); }
    if (o.box.ok && o.hasBody) { o.skinBody = Dist(o.box.c, o.body); }
    if (o.box.ok && o.hasHit) {
        o.skinHit = Dist(o.box.c, o.hit);
        o.thickDiff = o.hs.thick - o.box.flesh;
        o.lenDiff = o.hs.len - 2.0f * o.box.half[o.box.longAxis];
    }
    if (o.hasBody && o.hasHit) { o.bodyHit = Dist(o.body, o.hit); }
    const float pairs[3] = { o.skinBody, o.skinHit, o.bodyHit };
    for (float p : pairs) { o.named += p > kOffM; }
    o.named += o.box.ok && o.box.offAxis > kOffM;               // the bone not through its flesh
    o.named += o.thickDiff > -1.0e8f && std::fabs(o.thickDiff) > kOffM;   // the hitbox fatter / thinner than the flesh
    return o;
}

// ---- which ragdoll body drives which bone ----
// The hypothesis B1 tests: body i drives the archetype's bone i (the ragdoll script's order). The check: the bone whose box centre
// (world) is nearest body i's centre. Returns that bone's index (-1 = none with a box).
inline int NearestBone(const float body[3], const float (*boxWorld)[3], const bool* hasBox, int nBones)
{
    int best = -1;
    float bd = 1.0e30f;
    for (int i = 0; i < nBones; ++i) {
        if (!hasBox[i]) { continue; }
        const float d = Dist(body, boxWorld[i]);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

// ---- once per zombie type and state ----
// A [BODYMAP] table is logged once per (archetype, AI class, alive / dead) per level: the probe is for types, not for every zombie.
// b1.1: the class is part of the key (test 35: virals and volatiles share the biter's ragdoll file and were skipped as "seen").
inline unsigned ClassKey(const char* cls)
{
    unsigned h = 2166136261u;   // FNV-1a; "" / null = 0
    if (!cls || !*cls) { return 0; }
    for (const char* p = cls; *p; ++p) { h = (h ^ static_cast<unsigned char>(*p)) * 16777619u; }
    return h ? h : 1;
}
struct Seen {
    const void* arch[64];
    unsigned cls[64];
    bool alive[64];
    int n;
};
inline bool FirstOf(Seen& s, const void* arch, unsigned cls, bool alive)
{
    for (int i = 0; i < s.n; ++i) { if (s.arch[i] == arch && s.cls[i] == cls && s.alive[i] == alive) { return false; } }
    if (s.n < 64) { s.arch[s.n] = arch; s.cls[s.n] = cls; s.alive[s.n] = alive; ++s.n; }
    return true;
}

}  // namespace bodymap
