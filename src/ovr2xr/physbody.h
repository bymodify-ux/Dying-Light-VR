// physbody.h - the body's four layers, read once and shared (B1 / b1.1 / B2 of docs/plans/2026-12-14-physics-joints-holds-skeletons.md).
//   BodySkinRead: one AI's bones now - its archetype (J3; whole or DISMEMBERED ragdoll, or its class when it stands), per script bone
//                 the mesh element, its world matrix and its SKIN box (the element's extents), and which ragdoll body drives it.
//   BodyMapTick:  the [BODYMAP] probe (physics_bodymap, DEFAULT OFF, log only) - the four layers per zombie type, alive and dead.
// physbody.cpp is the only file with these engine names (IModelObject / IPhBody exports - named, no addresses); the maths is
// bodymap_logic.h / bodyattach_logic.h / skeleton_logic.h (unit-tested). Game thread only (physworld's tick).
#pragma once
#include <cstdint>
#include "bodyattach_logic.h"
#include "skeleton_logic.h"

namespace dlvr {

extern bool PhysBodyMap;   // physics_bodymap - B1 probe switch (physsettings.inc), ON for test 36

constexpr int kSkinMaxBones = 32;
struct BodySkin {
    const skel::Arch* arch = nullptr;
    bool alive = false;
    char cls[96] = {};                    // the logic-module class ("ZombieLogicModule"), "" = not found
    int nBones = 0;                       // the archetype's script bones
    int elem[kSkinMaxBones] = {};         // their mesh elements (-1 = not on this model)
    bodyattach::SkinBone bone[kSkinMaxBones] = {};
    int nBodies = 0;                      // ragdoll bodies now (0 = standing: no ragdoll)
    void* body[kSkinMaxBones] = {};
    float mass[kSkinMaxBones] = {};
    float bodyPos[kSkinMaxBones][3] = {};
    int boneOfBody[kSkinMaxBones] = {};   // the script bone body i drives (-1 = unknown)
    int bodyOfBone[kSkinMaxBones] = {};   // and back (-1 = no body: standing, or that limb is gone)
    int missing = 0;                      // script bones with no body (a dismembered ragdoll: > 0)
    bool byGeometry = false;              // the body -> bone map came from the bones' positions (dismembered, left / right tie)
    float totalKg = 0.0f;
};
// Game thread. False = not an AI we can read / a fault (the probe and the attach turn themselves off on a fault, with a line).
bool BodySkinRead(void* ai, int id, BodySkin* out);
// The bone's current world matrix (for a record's world point each frame). False = gone / a fault.
bool BodyBoneMatrix(void* ai, int elem, bodymap::Mtx34* m);
// One element's skin box (world matrix + extents) on any model. False = unreadable / a fault.
bool BodyElemSkin(void* model, int elem, bodyattach::SkinBone* out);
// The element with this name on any model, -1 = none / a fault.
int BodyElemId(void* model, const char* name);
// B3: the game's own stick record in a stuck DroppedItem (gamedll +6E9550 stores it; B0 research 1.2): the element it stuck to, the hit
// point and the shot direction in that element's frame. False = unreadable / not a sane record. Game thread.
bool BodyArrowRecord(void* dropped, int* elem, float localPt[3], float localDir[3]);
// The RTTI class name of a real game object (its vftable and type info inside the game / engine image - b1.1's guard). False = not one.
bool BodyClassName(void* obj, char* out, size_t n);

// B5a: what drives an AI's ragdoll now - read only (engine 2026-11-29, static read 2026-12-14). The AI's IPhysicsBind (+13FC50) ragdoll
// slot (+168, as bodygrab) = P; when P is a CODEPhysicsRagdoll, counted from the object's START, 0x700 before P (N4, rttibase_logic.h): +0x300 state, P+0xB3 flags (vtable slot 24 tests & 5), P+0x8D8 /
// P+0x3E4 (slot 23's gates), P+0x740 bone records; P+0x48 = its IPhysicsRagdollConfig, config+0x18 = the settings object (its class
// named), settings+0xB0 = AnimSpeedInfluence (what the ragdoll update +3B0280 scales the anim drive by), +0x08/+0x18/+0x28 (P's
// slots 33-35). Each field is only read after the class above it checks out.
struct LiveRagdoll {
    bool bound;            // the AI's physics bind read
    bool hasRagdoll;       // P not null
    char pClass[48];       // P's RTTI class
    bool odeRagdoll;       // P is CODEPhysicsRagdoll (the fields below are read)
    int state;             // P+0x300
    int flags;             // P+0xB3
    int gate8D8, gate3E4;  // P+0x8D8, P+0x3E4
    int bones;             // P+0x740
    char cfgClass[48];     // the settings object's RTTI class ("" = none / unreadable)
    bool haveInfluence;    // the settings object is a ragdoll's (its class names Ragdoll)
    float influence;       // settings+0xB0
    float s08, s18, s28;   // settings+0x08 / +0x18 / +0x28
};
bool BodyLiveRagdoll(void* ai, LiveRagdoll* out);
// IPhBody::GetGravityMode (export) of a body pointer; -1 = unreadable.
int BodyGravityMode(void* body);
// The engine exports resolved and no fault this session.
bool BodySkinReady();

void BodyMapTick(uintptr_t player, const float centre[3]);

// PF1: the level query's objects within r of c (out = object pointers, at most max). BodyGrabObjectsNear leaves out the entries that are no object of the
// +24 layout (ctlobj_logic.h, O1). Every list read of the physics plugin goes through here and is timed as "level list". Game thread.
int PhysObjectsNear(const float c[3], float r, uintptr_t* out, int max);

}  // namespace dlvr
