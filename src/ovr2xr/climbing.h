// Opt-in physical ledge prototype. Single-player testing only; no automatic mantle or teleport.
#pragma once
#include <cstdint>
#include <openxr/openxr.h>

namespace dlvr {
extern bool ClimbingEnable;
extern bool ClimbWallGrip;  // climb_wall_grip - any steep static wall is a hold (VR Climbing's grab-anywhere; test vest-25) // Default false. Requires the exact verified Steam engine.
extern bool SkillUnlock;    // skill_unlock - default false (Jay 2026-12-06 "Ship off"); the bootstrap acts on it at the next launch (skillpatch.cpp), the layer never
// Legacy compatibility gate. Tracking data now comes from controllers' coherent head/grip frame.
void ClimbPublishHead(const XrPosef& pose, XrTime displayTime, XrSpace appSpace, bool allowed);
bool ClimbReadHead(XrPosef& pose, XrTime& displayTime, XrSpace& appSpace, unsigned long long& receiptMs, bool& allowed);
bool ClimbNativeBuildSupported(); // Game-thread only: performs the one-time read-only file/export guards.
// trace 20261202_1330 (grapple_rope_swing): hand a velocity to the player as climbing's launches do (MoveController::ForceLogicJump
// +D4D330, height from v.y, capped 2 m). Touches none of climbing's own launch state. Game thread. false + why (a static string).
bool ClimbLaunchVelocity(uintptr_t player, const float v[3], const char** why);
// Pad thread BEFORE other grip consumers. Bits use controller order: left=1, right=2.
// Reservations remain consumed until the physical grip opens, even if the game-thread acquisition is refused.
unsigned ClimbPadPoll(bool blocked, unsigned weaponOwnedMask);
// After contextual grip consumers: reserve an otherwise unclaimed empty-hand press for a short catch window.
unsigned ClimbPadFinalize(unsigned otherOwnedMask, unsigned deferredLootMask=0);
bool ClimbActive();
bool ClimbInputOwned(); // Active hold or explicit native-hang handover awaiting a fresh walk body.
bool ClimbJumpPulseAvailable(); // Fresh supported on-foot context; unsupported states retain native A.
bool ClimbMantlePending(); // Deliberate pull-to-hip handoff; distinct from native-hang adoption.
bool ClimbMantlePadRequest(bool blocked); // Bounded native A request, only after physics acknowledges restoration.
unsigned ClimbInputOwnedMask(); // Controller bits: left=1, right=2; includes pending handover.
// Port (trace 20261127_1200): hands whose legacy bumper (L1 left / R1 right) climbing withholds - ClimbInputOwnedMask plus a grip
// cycle claimed WITH a fresh ledge contact. A no-contact catch-window reservation is NOT included. Controller bits, pad thread.
unsigned ClimbLegacyGripMask();
// Any thread: withdraw commands; native gravity restoration occurs only on the owning pre-step. why (trace 20261128_1350 T4): a short
// static name of the caller, named on the next "[CLIMB] gate: cancelled" line (nullptr = not named).
void ClimbCancel(const char* why = nullptr);
bool ClimbOwnsArms(); // a hold / handover / mantle / running pull-up / climbing flight (trace 20261204_1740) - swing.cpp's hit gate
// trace 20261128_1430 B3: the active hold's head . into-the-wall (1 = facing the wall), published each climbing tick while a hold is
// active; NaN when no hold / no wall direction / no head. Any thread (interlocked).
float ClimbHeadIntoWallDot();
void ClimbGameTick(void* vis); // Local player update tail, before the arm solve.
void ClimbBeforeStep(void* full);
void ClimbAfterStep(void* full, float dt);
bool ClimbHandPin(int rigSide, float worldGrip[3]); // Rig order: right=0, left=1.
// trace 20261130_1300: a ladder hold's hand in the GAME's ladder grip - the hand bone origin + rotation (3x3 row-major, basis in the
// columns), world. Rig order: right=0, left=1. False = no ladder grip on that hand (the palm pin / the controller as before).
bool ClimbLadderHand(int rigSide, float pos[3], float rot[9]);
// trace 20261201_2140 (item 4b): a hand holding a zipline's cable during a ride, in Jay's grip - the hand bone origin + rotation (3x3
// row-major, basis in the columns), world. Rig order: right=0, left=1. False = no zip hand on that side. Any thread.
bool ClimbZipHand(int rigSide, float pos[3], float rot[9]);
// trace 20261127_1530: the held (or mantle) edge anchor to aim the game's ledge search at; false when none is published for this
// player in the last 150 ms. Any thread (shared command lock). edge = the held edge's horizontal unit direction, zero when unknown
// (trace 20261127_1545).
bool ClimbAimAnchor(uintptr_t player, float out[3], float edge[3]);
// trace 20261129_2140 (climbing item 3): true = hide this HUD trigger's prompt (a LadderDI while the game's own ladder start is refused).
// HUD thread (looting.cpp SlotUpdateHook).
bool ClimbPoleHidesPrompt(void* trigger);
// trace 20261129_2140: the jump press edge while climbing owns the input (pad thread); a pole hold jumps off toward the head's look.
void ClimbPoleJumpPress();
// leapassist.cpp (test 51), game thread. The feet (the game's GetSimPos); full air control while a landing is helped (the game's own setter with our
// token; off = given back); any surface between two points <= 0.6 m apart, the player left out.
bool ClimbPlayerFeet(uintptr_t player, float out[3]);
void ClimbAirHold(uintptr_t player, bool on);
bool ClimbAnyRay(uintptr_t player, const float from[3], const float to[3]);
}
