// weaponcatch.h - catching the grip-thrown melee weapon by hand (plan docs/superpowers/plans/2026-12-11-weapon-throw-catch.md Task 7;
// spec docs/superpowers/specs/2026-12-11-weapon-throw-catch-design.md §6.4; trace docs/traces/20261211_1500_weapon_catch.md).
// throwable.cpp's flight detour hands over the item a grip throw launched; lidhand.cpp's tick decides the catch (weaponcatch_logic.h,
// unit-tested) and performs it with WH1's own world take. This file is only the hand-off between the two threads.
#pragma once

namespace dlvr {

// Any thread (throwable.cpp GripFlight, the physics step that launched it): the DroppedItem a grip throw just launched. rope = a Van
// Crane rope throw (type 19) - tracked only to say it is never offered for a catch. A newer item replaces an undecided older one.
// COST: one QPC read + an exclusive SRW lock around 5 writes, once per throw.
void WeaponCatchTrack(void* obj, bool rope);

struct WeaponCatchItem {
    void*    obj = nullptr;
    bool     rope = false;
    double   trackMs = 0.0;   // WeaponCatchNowMs() at the hand-off (the throw)
    unsigned gen = 0;         // changes with every hand-off (never 0 for a real one)
};

// Game thread (lidhand.cpp LidHandTick): a copy of the tracked item. False = nothing tracked. COST: one shared SRW lock + a copy.
bool WeaponCatchPeek(WeaponCatchItem* out);

// Game thread: the decision on item `gen` is over (caught or forgotten) - it is no longer tracked. A newer hand-off is kept.
void WeaponCatchDone(unsigned gen);

// The clock WeaponCatchTrack stamps with (QPC, ms).
double WeaponCatchNowMs();

// Fix list F1c (trace docs/traces/20261211_1420_throw_catch_build1.md): installs a detour on the contact landing +6E4A60 (Steam; EGL
// +6E49D0 through the buildrva table since trace 20261221_1000 - an UNKNOWN build refuses by name), at most one try a second, capped; every outcome named. Game thread: lidhand.cpp LidHandTick, while lid_by_hand is on (since
// trace docs/traces/20261221_1000_landing_take.md - it was CatchTick's, weapon_throw_grip only). NOT log-only since that trace: after a
// landing of a weapon the local player threw, the detour clears the game's 3 s take refusal (+1440). COST here: one load once live.
void WeaponCatchLandProbeTick();

// ---- STEP 2: THE LEFT-HAND WIELD (W1, trace docs/traces/20261211_1530_left_wield.md; Jay 2026-12-11 "A left catch wields it straight
// away"). Under D-448 "A" the left-wielded weapon IS hand 0's: the game holds it in hand 0, we draw it in the left hand.
// lidhand.cpp PromoteTake (game thread), a LEFT catch DRAWN with hand 0's type 12 Knife / 13 Stick: `inv` = the InventoryItem the take
// added (the same pointer the quick-slot rows and WeaponVis+0xB0 carry - INV-706). COST: one interlocked write, an event.
// F5b stage 1 (trace docs/traces/20261211_1900_f5b_left_gun_wield.md): `gun` = hand 0's type is a firearm (not the crossbow) - its left
// hold is the live mirror of the right one (wieldmirror.h), no grip row needed.
void WieldLeftArm(void* inv, bool gun);
// boneblend.cpp ItemCtlPlace (HookTail), hand 0, every update before any write: `inv` = HeldItemInventoryItem of hand 0's model (0 =
// empty), `fists` = the game's fists, `row` = the item's left grip row (-1 = none / not looked up). Publishes "hand 0's item IS the
// left-wielded one" (+ the row for the finger pass) - with a row >= 0, or for an armed GUN with none; a DIFFERENT non-fists item ends
// the wield (named once). Returns the new flag.
// COST: two interlocked reads, up to three interlocked writes.
// RUN F5B1 fix (trace docs/traces/20261211_2000_f5b1_wield_end_grapple_yank.md): `hand0Type` = hand 0's ItemType when it holds a DIFFERENT
// item while a gun wield is armed (-1 otherwise / not read). The grapple's hook (47) then HOLDS the gun wield over instead of ending it
// (wield_logic.h) - the gun is drawn left again when the game draws it back after the rope.
// fix round 2 (trace 20261213_1904): `thrPlaceable` = an armed THROWABLE's placement is known (ItemCtlPlace found its grip element) - a
// throwable is left only then; false for everything else.
bool WieldLeftUpdate(unsigned long long inv, bool fists, int row, int hand0Type, bool thrPlaceable);
// Game thread (lidhand.cpp): the armed wield is over now - a RIGHT catch's take, or the left gun thrown. Clears everything; named once.
void WieldLeftEnd(const char* why);
// Any thread: the weapon hand is the LEFT now (hand 0's item is the left-wielded one, as of the last ItemCtlPlace update). One load.
bool WeaponHandLeft();
// Any thread: WeaponHandLeft() AND the left-wielded item is a GUN (F5b stage 1). Two loads.
bool WeaponHandLeftGun();
// Any thread: a GUN is wielded left, or its wield is held over (the grapple's hook is drawn meanwhile) - what the trigger swap and the
// holsters' swapped sides follow. Four loads at most.
bool WieldLeftGunOrHeldOver();
// Any thread: the armed wield is a gun (armed, not yet necessarily placed - ItemCtlPlace's once-per-item lookup branches on it). One load.
bool WieldLeftArmedGun();

// F5b stage 1 Task 5 (trace docs/traces/20261211_1930_f5b_left_gun_inputs.md). The pad poll (ovr2xr.cpp dlvr_FilterScePad), once per
// poll BEFORE the L2 / R2 writes, with that poll's raw trigger reads: the swap latch (trigswap_logic.h) - wanted while a GUN is wielded
// left and no in-game menu is up, changed only while both triggers are let go (<= 0.05). Each change logged.
// COST: one Step (three compares) + one load; a line per change.
void TrigSwapPoll(bool gameMenu, bool lOk, float lt, bool rOk, float rt);
// Any thread: the LEFT trigger feeds R2 (fire) and the RIGHT trigger feeds L2 now. One load.
bool TriggersSwapped();
// Any thread: the left grip row published with the flag (-1 = not left / no row). One load.
int WieldLeftRow();
// Any thread: the armed InventoryItem (0 = none) - ItemCtlPlace's once-per-item lookup is keyed on it. One load.
unsigned long long WieldLeftInv();

// ---- LEFT-HANDED MODE (trace docs/traces/20261213_1840_dominant_hand.md; Jay 2026-12-13 "Dominant Hand", VR Comfort) ----
extern int DominantHand;   // dominant_hand - 0 Left, 1 Right (default)
// Game thread (boneblend.cpp ItemCtlPlace, hand 0, every update, BEFORE its WieldLeftInv() read): with Left, arms the left wield for hand
// 0's item when it is a one-handed melee / a firearm but the crossbow (`type0` = its ItemType, -1 = not read); with Right, ends a wield the
// mode armed. Each new item named once. COST: Right = one compare; Left = + one interlocked read.
void DominantHandStep(unsigned long long inv, bool fists, int type0);
// Game thread (ItemCtlPlace, hand 0, AFTER WieldLeftUpdate; `placedLeft` = its return): publishes "a weapon is drawn in the RIGHT hand".
void DominantHandAfter(unsigned long long inv, bool fists, bool placedLeft, int type0);
// Game thread (ItemCtlPlace, hand 1): hand 1's ItemType (-1 = empty / not read) - the bow is held there (INV-720).
void DominantNoteType1(int type1);
// Any thread (holster.cpp HolsterFlipPoll, and since fix round 2 TrigSwapPoll): Left mode wants the holsters mirrored / the triggers
// swapped now. Three loads.
bool DominantFlipWanted();
// ---- fix round 2 (trace docs/traces/20261213_1904_dominant_hand_fix2.md) ----
// Game thread (DominantHandStep): arm a THROWABLE as the left wield (a third kind: not a gun, no row). COST: four interlocked writes.
void WieldLeftArmThrowable(void* inv);
// Any thread: hand 0's item is a THROWABLE drawn in the left hand now. Two loads.
bool WeaponHandLeftThrowable();
// Any thread: the armed wield is a throwable (not necessarily placed yet). Two loads.
bool WieldLeftArmedThrowable();
// Game thread (lidhand.cpp PromoteTake, a RIGHT draw): in Left mode the caught weapon stays in the right hand until another item is drawn
// (Jay: moving it left "needs to be fixed"). Right mode: nothing. COST: one compare + two writes.
void DominantStayRight(void* inv);

}  // namespace dlvr
