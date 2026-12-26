// fistswap.h - the weapon wheel's badges: FISTS (releasing the weapon wheel on it puts the game's own fists in the hand; trace
// docs/traces/20261202_1545_fists_badge.md; Jay 2026-12-02: "switch to the games fists, that way you can punch enemies", "added and
// shipped on" - no setting) and DROP (the game's own _ACTION_DROP_ITEM route - flat BACKSPACE; trace
// docs/traces/20261202_1640_wheel_pointer_drop.md, Jay: "An additional badge, for dropping the weapon that's in hand currently").
// Idea from thefreemike31's hold-to-wield handoff (none of its code); the routes are the game's own, read in OUR gamedll
// (ENGINE_ARCHITECTURE "Hiding the weapon ... the game's own pair", its FISTS and DROPPING addenda).
#pragma once

#include <cstdint>

namespace dlvr {

extern bool WeaponHolsterExperimental;
extern bool LeftHandWeapons;
extern float LeftWeaponRot[3];   // left_weapon_rot_pitch/_yaw/_roll (boneblend ItemCtlPlace, the left akimbo weapon)   // left_hand_weapons - the engine's akimbo abilities (bootstrap XML + a runtime set)
// Per slot: reach offset XYZ, model position XYZ, model rotation XYZ, reach radius.
extern float WeaponHolsterTuning[8][10];   // weaponholster::kSlots (0..3 shoulders / thighs, 4..7 chest pistol + belts)
// Pad thread: request a physical slot interaction, numbered left/right shoulder, left/right thigh.
void WeaponHolsterRequest(int slot, int hand = 0);   // hand 0 right, 1 left (two-hand plan 2026-12-11)

// Pad thread (holster.cpp, weapons wheel only): the badges' state for the renderer - show = the weapons wheel is open and the game shows
// it; hot = which badge the pointer is on (wheel::kBadgeNone / kBadgeFists / kBadgeDrop).
void FistSwapPublishWheel(bool show, int hot);
// Pad thread: the weapons wheel was released on a badge and the game has committed its own (unchanged) slot - run that badge's action
// (wheel::kBadgeFists / kBadgeDrop) on the next local player update. Dropped if older than 1.5 s by then.
void FistSwapRequest(int kind);
// Render thread (overlay.cpp): draw the badges? (shown by the weapons wheel AND available: the SHA-pinned Steam build, single player,
// on foot, no scene). *hot = the badge pointed at.
bool FistSwapBadges(int* hot);
// Pad thread: may the badges take the pointer at all (same availability)? While false the weapons wheel behaves exactly as before.
bool FistSwapAvailable();
// Pad thread: trace a shoulder press or release when pickup diagnostics are enabled.
void FistSwapTraceShoulder(bool pressed);
// Game thread, from boneblend.cpp HookTail after the game's player update. Idle: two volatile reads.
void FistSwapGameTick(void* vis);
// hands_stay_empty (two-hand plan 2026-12-11): the game never draws a weapon into an empty right hand by itself (a safe-zone exit, a
// load). Pad thread, after the pad rules: any D-pad bit (a switch, a holster tap, the wheel) marks "the player chose" for 1.5 s.
extern bool HandsStayEmpty;
void FistSwapNotePad(unsigned dpadBits);
// Physical pickup -> equip (Jay 2026-12-11): pickup_equip / grip_to_hold. Game thread (lidhand's take).
extern bool PickupEquip;
extern bool GripToHold;
// Is the game hand empty (right: nothing or the fists; left: nothing)?
// A melee weapon (types 11..17) or a gun - an inventory item (desc at +88).
bool FistSwapIsWeapon(uintptr_t item);
// grip_to_hold: this hand holds an armed weapon (letting go of the grip will holster / put away / drop it).
bool FistSwapHoldArmed(int hand);
uintptr_t FistSwapSlotItem(uintptr_t player, int hand);                          // the raw slot, the fists included
bool HeldItemPut(uintptr_t player, int hand, uintptr_t item, bool armed);        // heldkeep.cpp
// A weapon slot holds a weapon (or one waits to be put back after a load). Game thread.
bool WeaponSlotOccupied(int slot);
// BP1: the weapons in the holsters and in the hands (inventory items, the fists left out), at most max. Game thread.
int FistSwapCarriedWeapons(uintptr_t* out, int max);
// test 33: this hand's held item type (any thread, published by the game tick), -1 empty / unknown.
int FistSwapHeldType(int hand);
// left_grip_fist: the left hand is empty, so its grip is a fist (punch), not L1 (the game's kick). Pad thread, lock-free.
extern bool LeftGripFist;
// holster_release_speed 0..1: how little the grip must open, inside a FREE holster zone, to holster the held weapon. 1 = instant (the
// first loosening), 0 = a deliberate opening. Outside a zone a drop still needs the full release.
extern float HolsterReleaseSpeed;
bool FistSwapLeftGripIsFist();
// Any thread (published by FistSwapGameTick): 0 the left hand is empty / fists, 1 a melee weapon, 2 a gun, 3 another item.
int FistSwapLeftHeldClass();
extern bool  TossPhysics;      // toss_physics
extern float TossSpeedScale;   // toss_speed_scale
extern bool  GunReturnHolster; // gun_return_holster (Tier 2, test vest-26; default off)
extern bool  DeathLoseHandWeapon; // death_lose_hand_weapon (WEAPONS WD2, round 18; default off): the hand's weapon is lost at a death
extern float ThrowGazeBlend, ThrowGazeConeDeg, ThrowGazeMinMps, ThrowGazeSpeedMps;   // throw_gaze_* (test vest-25)
extern bool  BatHit;          // bat_hit - stage 4: a held weapon striking an airborne (tossed) item launches it
extern float BatHitRadiusM;   // bat_hit_radius_m
extern float BatHitScale;     // bat_hit_scale
int FistSwapQuiverSlot();     // test vest-22: the shoulder slot the quiver holds (-1 none, 0 left, 1 right)
extern float WeightSwingLag;  // weight_swing_lag (boneblend: a heavy weapon held one-handed turns a little behind the hand)
int FistSwapWeightClass(int type);
bool FistSwapHandVelocity(int hand, float v[3]);
int FistSwapDroppedType(void* dropped);   // a world item's ItemType, -1 = unreadable
bool FistSwapLiveObject(uintptr_t o);   // a world item / live charge the bat scan moves (physworld skips it)              // the drawn hand's release velocity (game thread)
void FistSwapNoteFlight(void* obj, int by);   // F2: this item or charge was sent off (by = xray::By); propkick.cpp calls it after a kick
void FistSwapNoteAirborne(void* obj, int type, float wf);    // stage 4: a dropped world item that can be struck in the air   // 1 feather .. 4 heavy (the toss's classes)
extern bool  LeftTwoHand;     // left_two_hand (boneblend: the right hand steadies a left gun)
extern bool  LeftGripMirror;  // left_grip_mirror (boneblend: leftgrip_logic.h - supersedes left_melee_mirror / left_gun_mirror)
extern int   LeftMeleeMirror; // left_melee_mirror (boneblend: a left melee weapon mirrored from the right hand's hold)
extern int   LeftGunMirror;   // left_gun_mirror (boneblend: the left gun's hold mirrored from the right hand)
extern float LeftGunRot[3];   // left_gun_rot_pitch/_yaw/_roll (boneblend ItemCtlPlace, a gun in the left hand)
// One-hand damage for a two-handed weapon (two_handed_one_hand_damage, swing.cpp's hits). 1 = no change.
extern float TwoHandedOneHandDamage;
bool FistSwapHandEmpty(uintptr_t player, int hand);
bool FistSwapHoldsCharge(int hand);   // a live charge caught in this bare hand (LivePin). Game thread.
// The parry (parry.cpp): this hand's held inventory item (0 = empty or the fists) and its type (-1 = none / unreadable). Game thread.
uintptr_t FistSwapHeldItem(uintptr_t player, int hand, int* type);
// Select the inventory item `entry` into the game hand (left: the two-handed checks lifted); arms grip-to-hold. True = selected.
bool FistSwapEquip(uintptr_t player, int hand, uintptr_t entry, const char* why);

// test 31 (PHYSICS P2: attachments / upgrades): the inventory item FistSwapHeldItem returned -> its definition name, lower case
// ("machete_gold"; compare case-blind against the weapons table). False for 0, an unreadable ID or before the item scripts are read.
bool FistSwapItemName(uintptr_t item, char* out, int cap);

}  // namespace dlvr
