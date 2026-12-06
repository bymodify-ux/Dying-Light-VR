// Climbing item 1 (plan docs/superpowers/plans/2026-11-29-climb-item1-ledge-search.md, spec 2026-11-29-hand-climbing-combined-design
// §6.3; trace 20261129_1050): a ledge search for a lip ABOVE the hand. ProbeLedge (climbing.cpp) only casts tops from 0.12 m above the
// hand, so a lip higher than that is found only through the game's own record. Pure; a template over a short-ray cast so it is tested
// against a fake world (tests/ledge_search_logic_test.cpp). Every value below is a STARTING VALUE to tune in a run, not a measurement.
#pragma once

#include "climbing_logic.h"

#include <cmath>
#include <cstdint>

namespace dlvr {
namespace climbing {

enum class AboveResult { Ok, NoFace, NoSight, NoTop, NoRoom, NoRefine };

constexpr float kAboveSegmentM = 0.24f;                                  // our Cast refuses rays over 0.251 m
constexpr float kAboveFaceDy[4] = { 0.05f, -0.08f, -0.18f, -0.30f };    // face rays, relative to the hand
constexpr float kAboveFan[3] = { 0.0f, 0.55f, -0.55f };                 // rad about the vertical (as ProbeLedge)
constexpr float kAboveFaceBackM = 0.05f, kAboveFacePastM = 0.20f;       // face ray: hand - 0.05 .. hand + 0.20 (as ProbeLedge)
constexpr float kAboveSightOutM = 0.03f;                                 // the sight line ends this far out of the face
constexpr float kAboveTopFromM = 0.45f;                                  // tops searched from the hand + this (= Config handReachM)
constexpr float kAboveTopBelowFaceM = 0.10f;                             // ... down to the face hit - this
constexpr float kAboveTopInset[3] = { 0.025f, 0.06f, 0.12f };           // into the wall from the face (as ProbeLedge)
constexpr float kAboveTopMinUp = 0.75f;                                  // a top's normal.y at least this (= Config minTopUp)
constexpr float kAboveRoomUpM = 0.25f, kAboveRoomOutM = 0.10f, kAboveRoomInM = 0.20f;   // room over the top
constexpr float kAboveRefineBelowTopM = 0.05f;                           // the face recast just under the lip

// One segment after another, from -> to, each at most kAboveSegmentM; the first hit wins and is handed back as the cast made it (its own
// rayFrom / rayTo), so a recheck can replay it through a cast that refuses long rays.
template <class CastFn>
inline bool CastChain(Vec3 from, Vec3 to, CastFn&& cast, RayHit& hit)
{
    hit = {};
    const Vec3 d = Sub(to, from);
    const float len = Length(d);
    if (!std::isfinite(len) || len < 1e-4f) return false;
    const int steps = static_cast<int>(std::ceil(len / kAboveSegmentM));
    for (int i = 0; i < steps; ++i) {
        const Vec3 a = Add(from, Mul(d, static_cast<float>(i) / static_cast<float>(steps)));
        const Vec3 b = Add(from, Mul(d, static_cast<float>(i + 1) / static_cast<float>(steps)));
        if (cast(a, b, hit)) return true;
    }
    hit = {};
    return false;
}

// head / hand = game world; forward = the horizontal unit head -> hand. out.front / out.top = the refined face hit just under the lip and
// the top hit; the caller still runs ValidateLedge on it.
template <class CastFn>
inline AboveResult FindLedgeAboveHand(Vec3 head, Vec3 hand, Vec3 forward, uint64_t poseSequence, CastFn&& cast, LedgeCandidate& out)
{
    out = {};
    // 1. the face nearest the hand
    RayHit face{};
    Vec3 faceDir{};
    float best = 1e9f;
    for (float dy : kAboveFaceDy) {
        for (float ang : kAboveFan) {
            const float cs = std::cos(ang), sn = std::sin(ang);
            const Vec3 dir = { forward.x * cs + forward.z * sn, 0.0f, -forward.x * sn + forward.z * cs };
            Vec3 c = hand; c.y += dy;
            RayHit h{};
            if (!cast(Sub(c, Mul(dir, kAboveFaceBackM)), Add(c, Mul(dir, kAboveFacePastM)), h)) continue;
            const float dist = Length(Sub(h.point, hand));
            if (dist < best) { best = dist; face = h; faceDir = dir; }
        }
    }
    if (!face.hit) return AboveResult::NoFace;
    Vec3 n = face.normal; n.y = 0.0f;
    const float nl = Length(n);
    if (!(nl > 0.2f)) return AboveResult::NoFace;
    n = Mul(n, 1.0f / nl);
    // 1b. nothing between the head and the face (a hand poked through a fence or gap)
    RayHit blocked{};
    if (CastChain(head, Add(face.point, Mul(n, kAboveSightOutM)), cast, blocked)) return AboveResult::NoSight;
    // 2. the top, from above the hand down past the face hit
    RayHit top{};
    for (float inset : kAboveTopInset) {
        Vec3 from = Sub(face.point, Mul(n, inset));
        Vec3 to = from;
        from.y = hand.y + kAboveTopFromM;
        to.y = face.point.y - kAboveTopBelowFaceM;
        RayHit t{};
        if (CastChain(from, to, cast, t) && t.normal.y >= kAboveTopMinUp) { top = t; break; }
    }
    if (!top.hit) return AboveResult::NoTop;
    // 3. room over the top (a "top" under an overhang is not one to climb onto)
    RayHit roof{};
    Vec3 roomFrom = Add(face.point, Mul(n, kAboveRoomOutM)), roomTo = Sub(face.point, Mul(n, kAboveRoomInM));
    roomFrom.y = roomTo.y = top.point.y + kAboveRoomUpM;
    if (CastChain(roomFrom, roomTo, cast, roof)) return AboveResult::NoRoom;
    // 4. the face again just under the lip, so the front hit sits by the edge (ValidateLedge's 0.25 m)
    Vec3 c = hand; c.y = top.point.y - kAboveRefineBelowTopM;
    RayHit front{};
    if (!cast(Sub(c, Mul(faceDir, kAboveFaceBackM)), Add(c, Mul(faceDir, kAboveFacePastM)), front)) return AboveResult::NoRefine;
    out.front = front;
    out.top = top;
    out.poseSequence = poseSequence;
    return AboveResult::Ok;
}

}  // namespace climbing
}  // namespace dlvr
