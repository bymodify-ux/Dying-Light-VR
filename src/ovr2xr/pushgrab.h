// pushgrab.h - the open-hand push and grab on live enemies, one feature (spec docs/superpowers/specs/2026-10-31-open-hand-push-and-grab-
// design.md, plan docs/superpowers/plans/2026-10-31-open-hand-push-and-grab.md). An empty hand in contact with a standing hostile
// enemy (handcoll.cpp's contact) shoves it through the game's own hit (+DC7190 with the item Melee_CrowdBump - the game's own body
// bump) in the direction the hand moves, and a really hard shove also knocks it down the way the game's own PUSH handler does
// (SetShouldFall when the enemy's influence for PUSH is non-zero). The decisions are pushgrab_logic.h (unit-tested).
// The GRAB (plan Task 4; Jay: "Yes, build it that way"): squeezing the grip on a contact asks the game to knock the enemy down
// (SetShouldFall - the only native way a live enemy goes limp, RESEARCH §9 (c) / (c2)), waits up to 0.5 s for its ragdoll, then body
// grab's spring holds the ragdoll at the hand; letting go throws it with the hand's velocity through the game's own ragdoll velocity
// (HumanAI slot 307); the game gets it up. A break-free timer ends the hold. Single-player only: an enemy the engine replicates
// (co-op) is refused, named.
#pragma once

namespace dlvr {

extern bool  EnemyPushGrab;      // enemy_push_grab - master. DEFAULT ON (was OFF, Tier C). Needs hand_collision + body_grab.
extern float PushMinMps;         // push_min_mps - below this horizontal hand speed a contact does not push
extern float PushKnockdownMps;   // push_knockdown_mps - at or above it the shove also knocks the enemy down
extern float PushRearmS;         // push_rearm_s - a second push in the same contact after this long
extern float PushHardMps;        // push_hard_mps - at or above it a shove is the game's medium hit, below it the light one
extern float PlayerAiHelperRadiusM;   // player_ai_helper_radius_m - the player's AwayFromAIHelper XZ radius (the game's 0.6)
extern float GrabBreakFreeS;     // grab_break_free_s - a held enemy breaks free after this long
extern float GrabDropMps;        // grab_drop_mps - let go slower than this = dropped, faster = thrown
extern float PushGrabIntentSqueeze;   // push_grab_intent_squeeze - a hand squeezed this much when it would shove does not shove
extern float PushZombieMeleeRangeM;   // push_zombie_melee_range_m - ordinary zombies walk in to this melee range against the player

// Game thread, once per player update: HookTail AFTER the tail solve (the contacts are this update's). Off: one bool test.
void PushGrabTick();
// Pad thread (ovr2xr.cpp, after the loot / camouflage polls): the grab's grip machine. leftOwned / rightOwned = a press another
// feature took first (holster, two-hand, loot) - never a grab. withholdL1 / withholdR1 come back true from the press that starts a
// grab to its end, for that hand only (left grip = L1, right grip = R1). Off / not READY: both false at one bool test.
void PushGrabPoll(bool vrGrip, bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1);
// Any thread: this hand (body grab's index: 0 = LEFT, 1 = RIGHT) is grabbing a live enemy (the press seen, not ended).
bool PushGrabHandActive(int bodyGrabHand);
// Any thread: 1 = single player, 0 = co-op, -1 = unreadable (the grab's own session test; used by pumpsound's co-op fallback).
int PushGrabSessionSolo();
// The parry (parry.cpp): stagger a live enemy with the game's own medium body bump (Melee_CrowdBump through +DC7190, as the shove),
// from `origin` (world; the hit pushes away from it). Game thread. False + *why when refused (not READY, not an enemy, a fault).
bool PushGrabStagger(void* ai, void* player, const float origin[3], const char** why);
// Round A (impact.cpp): the game's own hit with the item Special_CollisionDamage x `damage` (the hit's strength multiplies the item's
// damage) from origin; and the knock-down (SetShouldFall, the shove's, when the enemy's PUSH influence allows it). Game thread.
bool PushGrabImpactHit(void* ai, void* player, float damage, const float origin[3], const char** why);
bool PushGrabKnockDown(void* ai, void* player, const char** why);
// Round B: the live grip (no ragdoll on a grab) and the grab-attack escape grip - settings.
extern bool  GrabLiveGrip;         // grab_live_grip
extern float GripPullM;            // grip_pull_m
extern float GripThrowDownMps;     // grip_throw_down_mps
extern bool  GripArmControl;       // grip_arm_control
extern bool  BreakoutGripEscape;   // breakout_grip_escape
extern float BreakoutGripPullM;    // breakout_grip_pull_m
// Round B (bodycombat.cpp): a shove from origin (hard = the medium body bump, else the light flinch); a downed enemy's ragdoll velocity
// (HumanAI slot 307); the live grip's hand pin for the arm solve (side 0 right; kPinGrip). Game thread except the pin (any).
bool PushGrabShove(void* ai, void* player, const float origin[3], bool hard, const char** why);
bool PushGrabIsEnemy(void* ai, void* player);   // PHYSICS K1: is this AI an enemy of the player (the game's own test)? Game thread. False when it cannot be asked
bool PushGrabRagdollVel(void* ai, const float vel[3]);
bool PushGrabHandPin(int side, float pos[3], float rot[9], int* mode);

// M5 (weaponbody.cpp): the body of the gun in `hand` (0 right) is against a live enemy: the open hand's shove, by the gun's own speed and weight.
// fresh = this touch just began, else a second shove waits push_rearm_s. dir = the way that point moves (world); said = the log's words. False =
// nothing sent (said empty: too slow or too soon). Never a shot, never damage. Game thread.
float PushGrabArmMps(int hand);   // how fast the arm itself moves this hand (the body's own way through the world is not in it); 0 = not known
bool PushGrabGunBash(int hand, void* ai, void* player, bool fresh, const float at[3], const float dir[3], float into, float handInto, float kg, char* said, int n);

}  // namespace dlvr
