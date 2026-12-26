// physworld.h - the HIGGS-style physical layer (test vest-25; Jay: "the physical world truly collides with our body, hands, and
// weapons. This is the solve I am looking for"). Reviewed design only - Skyrim VR's HIGGS (Mods\, review-only) is Havok code; none of
// it is used. What this layer does, per hand, every game update:
//  - WORLD: the held weapon (holder -> blade tip / barrel) and an empty hand (wrist -> fingertip) are tested against the world with the
//    engine's own ray (IGSObject::Raytrace, the climbing ray). Static geometry STOPS them: the drawn hand is pinned (boneblend's hand pin,
//    kPinGrip) back out of the surface by the depth it went in, while the real hand goes on. The game's melee still hits enemies.
//  - DROP: a weapon held this far past a blocking surface is torn from the hand (HIGGS's MaxHandDistance) - physics_drop_dist_m.
//  - BODIES: corpses, fallen enemies, severed limbs and loose physics props the hand or the weapon moves through are PUSHED with the
//    relative speed (the engine's own AddForceAtPos) - hands and weapons shove the physical world.
//  - FEEL: contact haptics by HIGGS's formula (base + speed + mass^0.6), a scrape buzz while sliding along a surface.
// Game thread only (fistswap's tick). Hand index: 0 = RIGHT, 1 = LEFT.
#pragma once
#include <cstdint>
#include "physguard_logic.h"   // PF3: PhysAlive's sites

namespace dlvr {

extern bool  PhysWorld;          // physics_world        - master (DEFAULT ON)
extern float PhysDropDistM;      // physics_drop_dist_m  - a held weapon pushed this far into a surface is torn away (0 = never)
extern float PhysHapticScale;    // physics_haptic_scale - contact haptics x this (HIGGS's values are 1)
extern bool  PhysPushBodies;     // physics_push_bodies  - hands / weapons shove corpses, ragdolls, limbs, props
extern float PhysPushScale;      // physics_push_scale   - the shove's share of the relative speed
extern bool  PhysJointSpike;     // physics_joint_spike  - J0 test switch: real ODE joints (physjoint.cpp moves this to physjoint.h). DEFAULT OFF
extern bool  PhysBodyMap;        // physics_bodymap - B1 [BODYMAP] probe (physbody.cpp). ON for test 36

void PhysWorldTick(uintptr_t player, const bool handEmpty[2], const int heldType[2]);
// PO3 (round 17): the physics update's budget (physbudget_logic.h). A scan that only looks for new things asks before it runs; false = the update has spent
// its 2 ms, wait for the next one (at most two in a row). The clock starts with PhysWorldTick and runs on through HeavyPropTick and ImpactTick. Game thread.
enum PhysScan { kScanPile = 0, kScanImpact = 1, kScanFit = 2, kScanProbes = 3 };
bool PhysBudgetMayRun(int scan);
// PO4b (round 17b): BodyGrabAisNear, but a second ask with the very same centre, radius and max in the same update gets the first answer (no level
// query). For the census (physskel.cpp) and the bodymap probe (physbody.cpp), which ask the same 8 m from the same point. Game thread.
int PhysAisNearShared(const float c[3], float r, void** out, int max);
// PF3 (round 17c): BodyGrabObjectAlive for a pointer kept across updates, with its site (physguard::Site): a refusal is counted and
// named in a capped line, so a caught fault in the check is placed without a pdb. Game thread.
bool PhysAlive(void* obj, int id, int site);
// boneblend's hand pin (HandPinAny): the blocked hand's grip pose, kPinGrip. Any thread.
bool PhysWorldHandPin(int side, float pos[3], float rot[9], int* mode);
bool PhysWorldTakeDrop(int hand);   // a weapon pushed past physics_drop_dist_m: fistswap drops it (taken once)
bool PhysWorldBlocked(int hand);    // the hand is held off a surface now
// HIGGS's grab for loose PHYSICS PROPS (not inventory items, not bodies - those have their own grabs): an empty hand squeezing on a
// prop's body holds it on a capped spring (it collides, lags, swings by its weight), letting go throws it with the hand (x1.2 past
// 2 m/s). Pad thread, after every other grip owner: claim a fresh squeeze on a published candidate; withhold that bumper while held.
extern bool  PhysGrabProps;      // physics_grab_props
extern float PhysGrabReachM;     // physics_grab_reach_m - the hand to the prop's centre
void PhysWorldGripPoll(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1);
bool PhysWorldRay(uintptr_t player, const float from[3], const float to[3], float hit[3], float normal[3]);   // any hit, player ignored
bool PhysWorldHolding(int hand);
// any thread: this hand has hold of something of ours, or its squeeze is taken for it already: a light prop, a heavy one, a limb, a cart, a thing on a
// head, a rebar, a tool that is stuck. From the press to the grip's end: no trigger of that hand is for anything else.
bool PhysHandTaken(int hand);
bool PhysWorldHoldingObject(const void* obj);   // either hand holds this prop now
// Round C: the first hit from -> to (<= 1 m) with its owner object (null = static geometry), the point refined to ~4 mm. Game thread.
bool PhysWorldRayOwner(uintptr_t player, const float from[3], const float to[3], float hit[3], float normal[3], void** owner);
// P1 (propstab.cpp): the offset the weapon was drawn with this update (it is held out of surfaces by this much). Game thread.
void PhysWorldPubWas(int hand, float out[3]);

extern bool RagdollShoveCap;   // ragdoll_shove_cap - K5, DEFAULT ON
// How much (0..1) of a shove that changes this ragdoll part's speed by dv may be given (partcap_logic.h). Ask once a shove: it is written down as given.
float RagdollShoveShare(void* ai, int body, const float v[3], const float dv[3]);

}  // namespace dlvr
