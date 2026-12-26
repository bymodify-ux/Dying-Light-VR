// physjoint.h - real engine joints (J0 of docs/plans/2026-12-14-physics-joints-holds-skeletons.md). The ONLY layer that makes, reads
// and destroys ODE joints; the hold core (J1) and the blades (J2) are its clients. physjoint.cpp is the only file that knows the
// IPhysics vtable slots and engine addresses; the decisions are physjoint_logic.h (tests/physjoint_logic_test.cpp).
// Game thread only (physworld's tick). Every engine call is SEH-guarded: one fault turns joints OFF for the session, not physics.
#pragma once
#include <cstdint>
#include "cart_logic.h"
#include "impale_logic.h"
#include "physhold_logic.h"
#include "physjoint_logic.h"

namespace dlvr {

extern bool PhysJointSpike;   // physics_joint_spike - J0 test switch (physsettings.inc), DEFAULT OFF

struct JointBreak {
    float forceN = 0.0f;      // > 0: breaks when either body's joint force passes this
    float torqueNm = 0.0f;    // > 0: ... or its joint torque
};

// True when joints can be made: every export resolved, no fault this session. (The slot check runs on the first physics object seen.)
bool JointsReady();
// A joint between body `bodyA` of objA's physics (the OWNER: the joint lives in its list) and body `bodyB` of objB (objB null = the
// static world). anchor: world point (Ball). Returns the joint's id (> 0), 0 = refused (logged). J0 wires Ball and Fixed.
int JointCreate(physjoint::Type t, void* objA, int bodyA, void* objB, int bodyB, const float anchor[3], physjoint::Purpose p,
                const JointBreak* brk);
// G2: OUR joint - six rows of ours (physhold_logic.h Rows) asked for by the engine's solver at every physics step, between body `body` of obj and
// the world. 0 = refused (logged; JointDrivesOk then says whether it can work at all). It pulls nothing until JointDriveSet gives it a drive.
int JointCreateDrive(void* obj, int body);
bool JointDriveSet(int id, const hold::Drive& d);
// R2: the same six rows, but between TWO bodies (other = null: the world): obj is threaded on a bar that other carries. Pulls on both alike.
int JointCreateSpit(void* obj, int body, void* other, int otherBody);
bool JointSpitSet(int id, const impale::Spit& s);
// R5: a cart's wheels (body against the world).
int JointCreateWheels(void* obj, int body);
bool JointWheelsSet(int id, const cart::Wheels& w);
// The body with its mass and inertia, as our rows read it. False until a drive was made once (the layout is checked then).
bool JointBodyRead(void* obj, int body, hold::Body* out);
unsigned JointDriveSteps(int id);   // how many physics steps have asked it so far
bool JointDrivesOk();               // joints are ready and the engine's layout is the one our rows were written for (unknown yet = true)
// The body as the solver has it: its frame's position and turn (x y z w).
bool JointBodyPose(void* obj, int body, float pos[3], float q[4]);
// The client is done with it: the next JointTick destroys it (with the alive checks first).
void JointEnd(int id);
bool JointAlive(int id);
// The force the joint carries on body 1 (N, world) and its size. False = unknown / gone.
bool JointForce(int id, float f[3], float* mag);
// Each game update, from physworld: the teardown sweep (alive checks, breaks, lifetimes) and the 1 s feedback lines. held: per hand
// (0 = RIGHT, 1 = LEFT) the prop physworld's hold has (null = none) - spike B's re-grab ends its joint.
void JointTick(uintptr_t player, void* const held[2]);
// The J0 spike (physics_joint_spike): gestures A / B / C on the props physworld's hold has (physjoint_logic.h SpikeStep).
void JointSpikeTick(void* const held[2], const int heldBody[2], const float handSpeed[2], const float palm[2][3]);
// IPhBody::GetAngularVel of body `body` of obj's physics (rad/s, world). PHYSICS' own read - the spin request to MAIN is closed.
bool JointBodyAngVel(void* obj, int body, float w[3]);

}  // namespace dlvr
