// Round B of the physics combat plan (docs/plans/2026-12-12-physics-combat-plan.md): the body as a weapon - pure rules, no engine.
// World is Y-up, metres, seconds. bodycombat.cpp measures the player's limbs (forearms, hands, tracked feet / shins) against the
// tracked enemies' bones (handcoll.cpp's shapes); pushgrab.cpp's live grip and the grab-attack escape use the grip rules.
//
// Jay 2026-12-12: "My arm should physically connect with the enemies arm, legs, chest, back, wrist, hands, forearms, calves ... I should
// not be required to grab them to make an impactful movement, however, grabbing can provide more leverage ... I do not want a grab to
// instantly turn the zombie into a ragdoll ... when the zombies attempt to grab the player ... I should be able to grab their body parts
// to get out of that move ... kick my physical legs to sweep the zombies legs ... This should apply to the large zombies as well."
//
// Engine limit (unchanged): a standing enemy is animation-driven. "Physical" for it means the game's own reactions chosen by WHERE and
// HOW HARD our limb met WHICH bone: a flinch, an arm knocked aside, a stagger, a knock-down (sweep); damage by the limb's energy (Round
// A's impact core). Once it is down it is a ragdoll and fully physical.
#pragma once

#include <cmath>

#include "impact_logic.h"

namespace dlvr {
namespace bodycombat {

using impact::V3;

// handcoll.cpp kBones order: 0 pelvis, 1 spine1, 2 spine3, 3 head, 4 l_upperarm, 5 r_upperarm, 6 l_forearm, 7 r_forearm, 8 l_hand,
// 9 r_hand, 10 l_thigh, 11 r_thigh, 12 l_calf, 13 r_calf.
enum class Region { Torso, Head, Arm, Thigh, Calf };
inline Region RegionOfBone(int bone)
{
    if (bone == 3) { return Region::Head; }
    if (bone >= 4 && bone <= 9) { return Region::Arm; }
    if (bone == 10 || bone == 11) { return Region::Thigh; }
    if (bone == 12 || bone == 13) { return Region::Calf; }
    return Region::Torso;
}
inline impact::Part PartOfRegion(Region r)
{
    return r == Region::Head ? impact::Part::Head : r == Region::Torso ? impact::Part::Torso : impact::Part::Limb;
}
inline const char* RegionName(Region r)
{
    return r == Region::Head ? "head" : r == Region::Arm ? "arm" : r == Region::Thigh ? "thigh" : r == Region::Calf ? "calf" : "torso";
}

enum class Limb { Hand, Forearm, Foot, Shin };
inline const char* LimbName(Limb l) { return l == Limb::Hand ? "hand" : l == Limb::Forearm ? "forearm" : l == Limb::Foot ? "foot" : "shin"; }
inline bool IsLeg(Limb l) { return l == Limb::Foot || l == Limb::Shin; }

enum class Reaction { None, Flinch, Deflect, Stagger, Sweep, KnockDown };
inline const char* ReactionName(Reaction r)
{
    return r == Reaction::Flinch ? "flinch" : r == Reaction::Deflect ? "arm knocked aside" : r == Reaction::Stagger ? "stagger"
         : r == Reaction::Sweep ? "LEG SWEEP" : r == Reaction::KnockDown ? "KNOCK-DOWN" : "none";
}

struct StrikeConfig {
    float minMps = 2.5f;        // strike_min_mps - slower is a touch (the hand stop / the shove own it)
    float hardMps = 3.5f;       // a forearm / kick this fast into the torso staggers (slower flinches)
    float sweepMps = 2.5f;      // sweep_mps - horizontal speed through a calf / low thigh that takes the legs
    float kneeM = 0.65f;        // a sweep must meet the leg below this height over the enemy's feet
    float kickKnockMps = 5.5f;  // a kick this fast into the torso of a grapple-able enemy knocks it down
    float heavyMul = 1.8f;      // heavy_strike_mul - a heavy enemy needs this much more speed, and is never swept / knocked down
    // the moving mass behind each limb (kg) - the energy for the damage, the momentum for nothing (reactions are by speed here)
    float handKg = 1.5f, forearmKg = 2.5f, footKg = 6.0f, shinKg = 8.0f;
};
inline float LimbKg(const StrikeConfig& c, Limb l)
{
    return l == Limb::Hand ? c.handKg : l == Limb::Forearm ? c.forearmKg : l == Limb::Foot ? c.footKg : c.shinKg;
}

struct StrikeIn {
    Limb limb = Limb::Hand;
    Region region = Region::Torso;
    float approachMps = 0.0f;   // the limb's speed INTO the shape (along the inward normal)
    float horizMps = 0.0f;      // the limb's horizontal speed (a sweep is sideways / through)
    float heightM = 1.0f;       // the contact's height over the enemy's feet
    bool heavy = false;
};

struct StrikeOut {
    Reaction reaction = Reaction::None;
    float massKg = 0.0f;
    float speed = 0.0f;         // the speed the damage is scored on
    const char* why = "";
};

inline StrikeOut ClassifyStrike(const StrikeConfig& c, const StrikeIn& s)
{
    StrikeOut o;
    const float mul = s.heavy ? c.heavyMul : 1.0f;
    o.massKg = LimbKg(c, s.limb);
    o.speed = s.approachMps;
    if (!std::isfinite(s.approachMps) || !std::isfinite(s.horizMps)) { o.why = "bad input"; return o; }
    // the leg sweep: through a calf (or a thigh low down) fast and sideways enough - it does not need to be "into" the leg much
    const bool legHit = s.region == Region::Calf || (s.region == Region::Thigh && s.heightM <= c.kneeM);
    if (legHit && s.horizMps >= c.sweepMps * mul && s.heightM <= c.kneeM + 0.15f) {
        o.reaction = s.heavy ? Reaction::Stagger : Reaction::Sweep;
        o.speed = std::fmax(s.approachMps, s.horizMps);
        o.why = s.heavy ? "a sweep on a heavy enemy - it staggers, it does not fall" : "the legs taken out from under it";
        return o;
    }
    if (s.approachMps < c.minMps * mul) { o.why = "too slow - a touch"; return o; }
    switch (s.region) {
    case Region::Head:
        o.reaction = Reaction::Flinch;
        o.why = "a blow to the head";
        break;
    case Region::Arm:
        o.reaction = Reaction::Deflect;
        o.why = "its arm knocked aside";
        break;
    case Region::Thigh:
    case Region::Calf:
        o.reaction = IsLeg(s.limb) ? Reaction::Stagger : Reaction::Flinch;
        o.why = IsLeg(s.limb) ? "a kick to the leg" : "a blow to the leg";
        break;
    case Region::Torso:
    default:
        if (IsLeg(s.limb)) {
            o.reaction = (!s.heavy && s.approachMps >= c.kickKnockMps) ? Reaction::KnockDown : Reaction::Stagger;
            o.why = o.reaction == Reaction::KnockDown ? "a full kick to the body" : "a kick to the body";
        } else if (s.limb == Limb::Forearm) {
            o.reaction = s.approachMps >= c.hardMps * mul ? Reaction::Stagger : Reaction::Flinch;
            o.why = "a forearm / elbow to the body";
        } else {
            o.reaction = Reaction::None;   // an open hand on the body: the shove (pushgrab.cpp) owns that reaction
            o.why = "a punch to the body (the shove owns the reaction)";
        }
        break;
    }
    return o;
}

// The strike's damage scored by the impact core: the limb's mass at its speed, the player's thresholds lowered to a strike's.
inline impact::Config StrikeImpactConfig(const impact::Config& base, const StrikeConfig& c, bool heavy)
{
    impact::Config k = base;
    k.playerMinMps = c.minMps * (heavy ? c.heavyMul : 1.0f);
    k.playerMinKg = 0.1f;
    k.minJ = std::fmin(base.minJ, 8.0f);
    k.staggerMomentum = 1e9f;   // the reaction is ClassifyStrike's, never the momentum tier's
    k.knockMomentum = 1e9f;
    return k;
}

// ---- the live grip: a hand closed on a standing enemy's bone, without knocking it down ----
struct GripConfig {
    float pullM = 0.22f;        // grip_pull_m - the hand this far from the gripped point (and moving) pulls / pushes it off balance
    float pullMps = 1.0f;
    float downM = 0.25f;        // a pull this far DOWN ...
    float downMps = 1.5f;       // grip_throw_down_mps - ... this fast: thrown to the ground
    float heavyMul = 1.6f;      // a heavy enemy needs this much more pull, and is never thrown down
    float armControlS = 0.9f;   // holding its arm: a small flinch this often keeps it from swinging that arm
};

enum class GripAction { None, Stumble, ThrowDown };
inline const char* GripActionName(GripAction a) { return a == GripAction::Stumble ? "STUMBLE" : a == GripAction::ThrowDown ? "THROW-DOWN" : "none"; }

struct GripOut { GripAction action = GripAction::None; V3 dir; const char* why = ""; };

// pull = the real hand minus the gripped point (world); vel = the real hand's velocity.
inline GripOut GripLeverage(const GripConfig& c, V3 pull, V3 vel, Region region, bool heavy)
{
    GripOut o;
    if (!impact::Finite(pull) || !impact::Finite(vel)) { o.why = "bad input"; return o; }
    const float mul = heavy ? c.heavyMul : 1.0f;
    if (!heavy && region != Region::Calf && region != Region::Thigh && pull.y <= -c.downM && vel.y <= -c.downMps) {
        o.action = GripAction::ThrowDown;
        o.dir = { vel.x, vel.y, vel.z };
        o.why = "pulled down hard";
        return o;
    }
    const V3 h = { pull.x, 0.0f, pull.z };
    const float hl = impact::Len(h);
    if (impact::Len(pull) >= c.pullM * mul && impact::Len(vel) >= c.pullMps * mul && hl >= 0.5f * c.pullM * mul) {
        o.action = GripAction::Stumble;
        o.dir = impact::Mul(h, 1.0f / hl);
        o.why = heavy ? "a heavy enemy dragged off balance" : "dragged off balance";
        return o;
    }
    o.why = "holding";
    return o;
}

// ---- the grab-attack escape: a hand that closed on the grabbing zombie and wrenched it away ----
// rel = the hand minus the head (tracking space - the body's own moves cancel). Arms on a grip that touches the grabber; fires once
// when the hand has moved escapeM from where it closed at escapeMps; re-arms only after the grip opens.
struct EscapeGrip {
    bool armed = false, fired = false;
    V3 start;
    bool Update(bool gripping, bool touching, V3 rel, float speedMps, float escapeM, float escapeMps)
    {
        if (!gripping) { armed = false; fired = false; return false; }
        if (!armed && !fired && touching) { armed = true; start = rel; return false; }
        if (!armed) { return false; }
        if (impact::Len(impact::Sub(rel, start)) >= escapeM && speedMps >= escapeMps) { armed = false; fired = true; return true; }
        return false;
    }
};

// ---- the tracking -> game world map the rig uses for the hands (boneblend.cpp SolveArmIk): world = anchor + Ry(yaw) (p - head) ----
inline V3 TrackingToWorld(V3 anchor, float cby, float sby, V3 head, V3 p)
{
    const float ox = p.x - head.x, oy = p.y - head.y, oz = p.z - head.z;
    return { anchor.x + (ox * cby + oz * sby), anchor.y + oy, anchor.z + (-ox * sby + oz * cby) };
}

}  // namespace bodycombat
}  // namespace dlvr
