// bodyattach_logic.h - B2: the attach record (docs/plans/2026-12-14-physics-joints-holds-skeletons.md 6.3, 7.0, 8.3). Engine-free.
// What a stuck arrow keeps (B0 research 1.2: owner, mesh element, point and direction in that element's frame) plus a depth - for our
// grabs, stabs and contacts. Test 35's verdict: the point comes from the SKIN box (the bone's own extents), never the hitbox surface
// (the hitboxes are 3-6 cm fatter than the flesh on the torso / head / hands). The runtime (physattach.cpp) reads the bones; this file
// picks the skin point, stores it in the bone's frame and turns it back into a world point. Tests: tests/bodyattach_logic_test.cpp.
#pragma once
#include <cmath>
#include <cstdint>
#include "bodymap_logic.h"

namespace bodyattach {

using bodymap::Mtx34;

// One bone's skin as the engine gives it: its element world matrix and its extents box in the element's own (unscaled) units.
struct SkinBone {
    bool ok;
    Mtx34 m;
    float mn[3], mx[3];
};

// The skin point nearest a world point p.
struct SkinHit {
    int bone;           // index into the bones given (-1 = none)
    float local[3];     // the point ON the skin box, in the bone's element frame (element units - what the record keeps)
    float localN[3];    // the skin's outward normal there, element frame (unit length in element units)
    float world[3];     // that point in the world now
    float worldN[3];    // and its normal, world, unit
    float signedM;      // p to the skin, metres: > 0 outside (a hand off the skin), < 0 inside (a tip in the flesh: -depth)
};

inline float Len(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

// p against one bone's box. False = a bad bone (singular frame / an empty box).
inline bool PickOne(const SkinBone& b, const float p[3], SkinHit* h)
{
    if (!b.ok) { return false; }
    float l[3];
    if (!bodymap::ToLocal(b.m, p, l)) { return false; }
    float sc[3];
    for (int k = 0; k < 3; ++k) {
        sc[k] = std::sqrt(b.m.m[k] * b.m.m[k] + b.m.m[4 + k] * b.m.m[4 + k] + b.m.m[8 + k] * b.m.m[8 + k]);
        if (!(b.mx[k] > b.mn[k]) || !(sc[k] > 1.0e-6f)) { return false; }
    }
    bool inside = true;
    for (int k = 0; k < 3; ++k) { inside = inside && l[k] >= b.mn[k] && l[k] <= b.mx[k]; }
    float q[3] = { l[0], l[1], l[2] }, n[3] = { 0.0f, 0.0f, 0.0f };
    if (inside) {
        // the nearest face, measured in metres (the frame may be scaled per axis)
        int axis = 0;
        float best = 1.0e30f;
        bool toMax = false;
        for (int k = 0; k < 3; ++k) {
            const float dLo = (l[k] - b.mn[k]) * sc[k], dHi = (b.mx[k] - l[k]) * sc[k];
            if (dLo < best) { best = dLo; axis = k; toMax = false; }
            if (dHi < best) { best = dHi; axis = k; toMax = true; }
        }
        q[axis] = toMax ? b.mx[axis] : b.mn[axis];
        n[axis] = toMax ? 1.0f : -1.0f;
        h->signedM = -best;
    } else {
        for (int k = 0; k < 3; ++k) { q[k] = l[k] < b.mn[k] ? b.mn[k] : (l[k] > b.mx[k] ? b.mx[k] : l[k]); }
        // outward normal: from the box point toward p, per axis in metres
        float d[3], m = 0.0f;
        for (int k = 0; k < 3; ++k) { d[k] = (l[k] - q[k]) * sc[k]; m += d[k] * d[k]; }
        m = std::sqrt(m);
        h->signedM = m;
        if (m > 1.0e-7f) { for (int k = 0; k < 3; ++k) { n[k] = d[k] / m; } }
    }
    for (int k = 0; k < 3; ++k) { h->local[k] = q[k]; h->localN[k] = n[k]; }
    bodymap::ToWorld(b.m, q, h->world);
    // the normal to the world: the frame's rotation part, normalised (a scaled frame scales it)
    const float tip[3] = { q[0] + n[0], q[1] + n[1], q[2] + n[2] };
    float tw[3];
    bodymap::ToWorld(b.m, tip, tw);
    float wn[3] = { tw[0] - h->world[0], tw[1] - h->world[1], tw[2] - h->world[2] };
    const float wl = Len(wn);
    for (int k = 0; k < 3; ++k) { h->worldN[k] = wl > 1.0e-9f ? wn[k] / wl : 0.0f; }
    return true;
}

// The skin point nearest p over all bones: the smallest signed distance wins (inside two boxes = the deeper one). False = no bone.
inline bool SkinPick(const SkinBone* bones, int n, const float p[3], SkinHit* out)
{
    bool any = false;
    for (int i = 0; i < n; ++i) {
        SkinHit h{};
        if (!PickOne(bones[i], p, &h)) { continue; }
        if (!any || h.signedM < out->signedM) { *out = h; out->bone = i; any = true; }
    }
    if (!any) { out->bone = -1; }
    return any;
}

// ---- the record ----
enum class Purpose : int { None = 0, Grab = 1, Stab = 2, Contact = 3 };
inline const char* PurposeName(Purpose p)
{
    return p == Purpose::Grab ? "grab" : p == Purpose::Stab ? "stab" : p == Purpose::Contact ? "contact" : "none";
}
struct Record {
    bool live;
    Purpose purpose;
    const void* ai;     // the owner (re-validated by its engine id before every read)
    int id;             // its engine id
    int bone;           // the archetype's script bone (= ragdoll body index on a whole ragdoll - test 35: 14 of 14)
    float local[3];     // the skin point in that bone's element frame
    float localN[3];    // the skin's outward normal there
    float depthM;       // how deep under the skin the contact sits (0 = on the skin: a hand; > 0: a blade's tip)
    uint64_t startMs;
    float peakTrailM;   // the farthest the hand / tip has been from the record's world point while it lived (the trail)
};
// The record's world point and normal under the bone's CURRENT matrix (animation or ragdoll moved it). depth pushes the point
// inward along -normal (a blade's tip under the skin).
inline void WorldOf(const Record& r, const Mtx34& m, float pos[3], float nrm[3])
{
    float q[3] = { r.local[0], r.local[1], r.local[2] };
    bodymap::ToWorld(m, q, pos);
    const float t[3] = { q[0] + r.localN[0], q[1] + r.localN[1], q[2] + r.localN[2] };
    float tw[3];
    bodymap::ToWorld(m, t, tw);
    float n[3] = { tw[0] - pos[0], tw[1] - pos[1], tw[2] - pos[2] };
    const float l = Len(n);
    for (int k = 0; k < 3; ++k) { nrm[k] = l > 1.0e-9f ? n[k] / l : 0.0f; }
    for (int k = 0; k < 3; ++k) { pos[k] -= nrm[k] * r.depthM; }
}
inline Record Make(Purpose p, const void* ai, int id, const SkinHit& h, float depthM, uint64_t nowMs)
{
    Record r{};
    r.live = true;
    r.purpose = p;
    r.ai = ai;
    r.id = id;
    r.bone = h.bone;
    for (int k = 0; k < 3; ++k) { r.local[k] = h.local[k]; r.localN[k] = h.localN[k]; }
    r.depthM = depthM > 0.0f ? depthM : 0.0f;
    r.startMs = nowMs;
    return r;
}

// ---- grab lifecycle per hand: a new held body starts a record, the same one keeps it, none / another ends it ----
enum class GrabStep : int { Nothing = 0, Start = 1, Keep = 2, End = 3, Restart = 4 };
inline GrabStep StepGrab(const Record& r, const void* heldNow, int heldId)
{
    if (!heldNow) { return r.live ? GrabStep::End : GrabStep::Nothing; }
    if (!r.live) { return GrabStep::Start; }
    return (r.ai == heldNow && r.id == heldId) ? GrabStep::Keep : GrabStep::Restart;
}

}  // namespace bodyattach
