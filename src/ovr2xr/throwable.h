// Throwing by hand (VR) - docs/superpowers/specs/2026-10-14-throwables-design.md, Build A. Settings live in throwable.cpp
// (each with its [DEP:] marker); the kSettings rows are in ovr2xr.cpp next to the throw_* rows. The decision is
// throwable_logic.h (unit-tested); throwable.cpp reads the inputs on the scePad poll, applies the L2 / R2 bytes the
// decision asks for, keeps the right hand's history and logs the THROWABLE event lines. The game-side detours
// (set-state / launch / aim point / controller Update) are Task 4 and live in throwable.cpp too.
#pragma once

#include "throwable_logic.h"

namespace dlvr {

extern bool  ThrowableHandEnable;   // throwable_hand_enable - master. DEFAULT ON (2026-10-16, Jay: "Ship disk for throwable").
extern float ThrowableFullSpeed;    // throwable_full_speed  - hand m/s that gives the item's own full speed
extern float ThrowableStillSpeed;   // throwable_still_speed - hand m/s below which a let-go is a drop
extern bool  ThrowableStarHandVelocity;   // throwable_star_hand_velocity - stars / knives / axes fly with the hand's
                                          // velocity (issue 4; flight detour +6E6D70). SHIPS ON (Tier A).

// Once per scePad poll, from dlvr_FilterScePad right after BowDrawPadByte and BEFORE the mod-menu block. Writes the
// L2 byte p[0x08] (255 = held by the layer, 0 = withheld) and the R2 byte p[0x09] (0 while a throwable is out), and may
// clear the D-pad left / right bits (0x80 / 0x20) for the polls a cancel holds a switch back. throwable_hand_enable=0
// with nothing in flight, or the game not resolved -> returns at its first line and the bytes are untouched.
void ThrowablePadByte(unsigned char* p);

// Called on every scePad poll, just before ThrowablePadByte, and self-throttled to once a second (camhook.cpp's 1 Hz
// install loop, where ThrowTick runs, is behind the invariants gate and outside Task 3's files): resolves the gamedll /
// engine bases once, installs the four game-side detours (Task 4: set-state, launch, aim point, the throw controller's
// Update - the pad side readies nothing until all four are live; a prologue mismatch refuses for the session), logs
// ARMED / NOT ARMED (naming the setting, the module or the detour) on every change, and the detours' 5 s status line
// (LOG_PERIODIC).
void ThrowableTick();

// The hand at the RT let-go (pad thread writes, game thread reads; a seqlock). posWorld = the right grip in game world
// space (camera + R*(grip - reported head)), velWorld = the hand's velocity in game world space (m/s, the stroke's
// direction x the fastest speed in the window; zero when no motion was measured), ageMs = ms since the let-go.
// False = no snapshot yet, a torn read, or the let-go's mapping to world was not available (named in its Release line).
bool ThrowableReleaseSnapshot(throwable::Vec3& posWorld, throwable::Vec3& velWorld, double& ageMs);

// The local player's throw controller [player+0xC28] as read on the latest armed poll, or null (not armed, no player,
// a fault). For the game-side hooks: anything else that reaches them is not ours.
void* ThrowableLocalCtrl();

// Game thread (Task 4's controller-Update detour) consumes the pending cancel: true once per requestCancel the
// decision issued. The pad thread NEVER calls set-state (Task 1 step 5 / INV-566: unlocked read-modify-write).
bool ThrowableTakeCancelRequest();

// True while the decision is in Releasing (our RT let-go happened, the game's release not yet seen).
bool ThrowableReleasePending();

// True while the latest poll wrote L2 = 255 (a readied or cancelling throwable). For a caller that would otherwise zero
// L2 after this filter (the mod-menu block): L2 dropping while the game state is 2 throws (INV-566).
bool ThrowableHoldsL2();
// The grappling hook is the selected item, on foot (pad thread; false while throwable_hand_enable is off - its poll returns early).
// grapple_rope_swing's throw wait (trace 20261202_1330).
bool ThrowableHookSelected();

// Ruling R24: true while the throwable decision is not Idle - Readying / Readied / Releasing or any cancel wait (as of
// the latest scePad poll; false while throwable_hand_enable=0 and nothing is in flight). The melee throw (throw_enable)
// and the VR swing (melee_swing_mode=2) do not trigger while it is true. One volatile load - any thread.
bool ThrowableBusy();
// Test vest-16: which hand throws (0 right, 1 left) - the vest sets it at a draw and back to 0 at the end. The let-go grip, the hand
// history (the throw's speed and direction) and the release point follow that hand. Any thread.
void ThrowableSetHand(int hand);
// Activation (test vest-23). Pad thread: the activation button for `hand` (0 right / 1 left); does that hand hold a readied explosive
// (the button is the activation's then)? Game thread: an unactivated let-go to drop inert - its hand, -1 = none (taken once).
extern bool  ThrowKickCut;          // throw_kick_cut (K3, hidden)
extern bool  ThrowableRequireArm;   // throwable_require_arm
extern float ThrowableArmFuseS;     // throwable_arm_fuse_s
void ThrowableArmPress(int hand);
bool ThrowableArmed();
bool ThrowableJustLaunched(uintptr_t obj);                   // launched by the local player in the last 400 ms (its thrower's hand is still on it)                                       // an activated throwable is still in the hand (its countdown runs)
bool ThrowableLaunchedWithin(double ms);                     // any object of the local player's
bool ThrowableObjMove(uintptr_t obj, const float p[3]);      // a live projectile moved (IControlObject::SetWorldPosition). Game thread.
// F3 (WEAPONS, weaponflight.cpp). What a thrown object is now: -1 = no explosive class, 0 = an explosive that will not go off by itself (not launched,
// no fuse, or gone off already), 1 = live, its fuse can be set, 2 = live, breaks on touch, 3 = live, goes by a trigger of its own.
int ThrowableCharge(void* obj);
bool ThrowableGoOffIn(void* obj, float s);                   // a charge of kind 1: its class's own "go off in s seconds" (the old fuse is dropped). Game thread.
uintptr_t ThrowableTakeLaunched();                           // the last object the local player launched, told once (0 = none new)
bool ThrowableObjLaunched(uintptr_t obj);                    // a throwable object's launched byte (+0x3B0)
bool ThrowableArmOwns(int hand);
int ThrowableTakeInertDrop();

// The decision's parameters with the live settings applied (Task 4's ThrownVelocity call uses the same values).
throwable::Params ThrowableParams();

// ---- the GRIP melee throw's flight (plan 2026-12-11-weapon-throw-catch Task 5, trace 20261211_1300_gripthrow_flight) ----
// Pad thread (meleethrow.cpp GripThrowPressPoll, on every right-grip let-go while weapon_throw_grip=1): ask ThrowablePadByte, later in
// the same poll, to take the let-go snapshot (the hand history is pad-thread-only). Skipped there while ThrowableBusy (a throwable's
// own snapshot is never overwritten). logIt = the press was a free one (a LET-GO SNAPSHOT line). COST: two bool writes.
void ThrowableGripSnapshotRequest(bool logIt);
// Game thread (meleethrow.cpp ThrowFrame) at a grip throw the game accepted: the next computing flight step of the local player's
// thrown item (within 1.5 s) is the grip-thrown weapon - FlightHook hands it to the catch and, if the let-go snapshot is the grip's
// and <= 300 ms old, gives it the hand's velocity. rope = the queued throw type is 19 (Van Crane). Refuses by name (one line) while
// the flight detour is not live. COST: two volatile writes, one QPC read, one line.
void ThrowableGripLetGo(bool rope);

}  // namespace dlvr
