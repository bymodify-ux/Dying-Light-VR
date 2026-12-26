// Melee throw (VR gesture) - docs/superpowers/specs/2026-09-30-melee-throw-design.md. Settings live in meleethrow.cpp
// (each with its [DEP:] marker); the kSettings rows are in ovr2xr.cpp next to melee_r2_suppress. No OpenXR types
// here, so boneblend.cpp can include it for ThrowViewPhase alone.
#pragma once

namespace dlvr {

extern bool  ThrowEnable;          // throw_enable           - master. DEFAULT ON.
extern float ThrowHeightY;         // throw_height_y         - READY line, head-yaw frame metres, +Y up
extern float ThrowTrigPress;       // throw_trig_press
extern float ThrowTrigRelease;     // throw_trig_release
extern float ThrowReleaseSpeed;    // throw_release_speed    - m/s forward at the let-go
extern float ThrowSwingHoldoffMs;  // throw_swing_holdoff_ms
extern bool  WeaponThrowGrip;      // weapon_throw_grip      - the grip arms the throw (the only source - RT is off). LOCKED ON.

// Grip throw (plan 2026-12-11-weapon-throw-catch Task 4). The owner of the right grip at a press, as ovr2xr.cpp's pad poll names it
// (0 = none; the first true in this order - trace 20261211_1215_gripthrow_arm).
enum GripOwner {
    kGripOwnerNone = 0, kGripOwnerBlocked, kGripOwnerClimb, kGripOwnerHolster, kGripOwnerLidZone, kGripOwnerLoot, kGripOwnerCamo,
    kGripOwnerPushGrab, kGripOwnerCarried, kGripOwnerTwoHand, kGripOwnerBody, kGripOwnerWristPlace, kGripOwnerHolsterPlace, kGripOwnerGripHold,
    kGripOwnerCount
};
// Pad thread, once per pad poll, AFTER every right-grip consumer has polled (ovr2xr.cpp, right after ClimbPadFinalize). Decides each
// right-grip press once: free = no owner at its start; while `pending` (loot's limb query still deciding it) the verdict waits. The
// verdict is published for ThrowFrame. weapon_throw_grip=0 -> returns at its first line. COST: a few compares; one volatile write
// per press.
void GripThrowPressPoll(bool gripOk, float squeeze, int owner, bool pending);
// F5a, the gun throw (trace docs/traces/20261211_1656_gun_throw.md): the pad thread's verdict on the current weapon-hand grip press, the
// same value ThrowFrame reads - (id << 1) | free; 0 = no press decided yet. Any thread. COST: one 64-bit interlocked read.
long long GripThrowPressVerdict();

// Once per primary WeaponMeleeController slot-16 frame, from swing.cpp DriverFrame after the detector (game thread,
// inside the driver gate). Returns true when the swing must NOT call the hit this frame. throw_enable=0 or not armed
// -> false at the first lines. velValid + (vx, vy, vz) = the detector's velocity this frame, APP space, m/s.
bool ThrowFrame(void* self, const float gripPos[3], const float headPos[3], const float headQ[4], bool poseOk,
                bool velValid, float vx, float vy, float vz, double tMs);

// Once a second from camhook.cpp's install loop: checks the settings, resolves the game functions, logs ARMED /
// NOT ARMED (naming the setting) on every change.
void ThrowTick();

// Test vest-23 (Jay after test 22: the toss "did break the throw action. I was unable to throw the weapon with enough force with either
// hand to accurately attack an enemy"): a FAST GRIP RELEASE of a right-hand melee weapon asks for the game's own throw (it damages and
// sticks), readied and thrown in one go. Pad / game thread: one request; ThrowFrame runs it. MeleeThrowGripResult: 0 pending / none,
// 1 thrown, -1 refused (the caller tosses instead). MeleeThrowBusy: a trigger READY is open - a grip let-go must not toss the weapon.
void MeleeThrowRequestGrip();
int  MeleeThrowGripResult();
bool MeleeThrowBusy();
extern float GripThrowSpeed;   // grip_throw_speed: m/s of hand speed at the let-go that makes it the game's throw

// [VIEWBODY]'s throw buckets (render thread): 1 = READYING/READY now, 2 = within 1.5 s of a THROW call, else 0.
int ThrowViewPhase();

// ovr2xr.cpp: melee_r2_suppress's live value (its global is file-local there).
bool MeleeR2SuppressOn();

}  // namespace dlvr
