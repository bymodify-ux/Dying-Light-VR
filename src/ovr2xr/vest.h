// vest.h - the chest vest: four FREE slots for utilities and consumables (Jay after test two-hand-7).
//   - Put an item on a slot: grip an EMPTY slot with an empty hand = the game's selected quick item (item wheel) goes there; with the
//     TRIGGER held at that grip = a medkit. A world item carried by hand (lid_by_hand) and let go at an empty slot is taken into the
//     inventory and goes there. The slot shows the item's model where the hand put it, at all times.
//   - Draw: grip an occupied slot with an empty hand.
//       medkit             - keep the grip, hold the trigger (vest_medkit_hold_ms) = heal (the game's heal, D-pad down).
//       snack / drink      - bring it to the mouth = used (select + the game's use-equipment, L2).
//       booster (inhaler)  - at the mouth, pull the trigger = used.
//       throwable          - RIGHT hand: drawn readied; let go of the grip with a throw = thrown (the throwable layer's flight);
//                            let go back on the vest = put back.
//   - Drawing never selects or uses anything (the game's equip of a booster consumes it): the hand holds only a model; the game's
//     select + use happen at the gesture (Jay 2026-12-11).
//   - Let go of a drawn item (grip to hold, Jay 2026-12-11): on its own / a full slot = back to its slot; on an empty slot = moved there;
//     at the satchel = off the vest (stays in the inventory); anywhere else = DROPPED into the world at the hand (the game's drop of one).
//   - A loose item carried by hand (lidhand: world / loot box) takes the same gestures: brought to the mouth / triggered = taken into the
//     inventory and used at once. Let go at an empty slot = stowed there, at the satchel = inventory, elsewhere = dropped (lidhand).
// THREADS: the pad thread owns the grip edges (VestPadOwns, VestPadByte, VestThrowFeed); every game read / call and the visuals are on
// the game thread (VestGameTick, from FistSwapGameTick, local player only).
#pragma once

#include <cstdint>

namespace dlvr {

extern bool  VestEnable;          // vest_enable - master (the old left-chest heal zone is off while this is on)
extern float BowBackSlant;
extern float BowBackDrop;
extern int   QuiverAxis;
extern bool  QuiverFlip;
extern float QuiverDrop;
extern bool  VestInstantThrow;    // vest_instant_throw - pick up a throwable anywhere = readied in that hand (let go throws)
extern float VestSpread;          // vest_spread    - each column's distance from the centre line, metres
extern float VestTopY;            // vest_top_y     - the top row's height below the eyes (body frame, +Y up)
extern float VestRowGap;          // vest_row_gap   - the lower row this much below the top row
extern float VestFrontZ;          // vest_front_z   - front / back (+Z behind, so the chest is negative)
extern float VestMedkitTiltDeg;   // vest_medkit_tilt_deg - a medkit on a slot stood up against the body (test vest-25)
extern float VestMedkitInM;       // vest_medkit_in_m     - and pulled this much toward it
extern float VestRadius;          // vest_radius    - a slot's reach
extern float VestMouthRadius;     // vest_mouth_radius - how close to the mouth a snack / drink / booster must come
extern int   VestMedkitHoldMs;
extern float VestSlotOff[7][3];   // vest_s1..7_dx/_dy/_dz (5 = the waist pouch, 6 / 7 the belts) - each slot's own offset from the grid (the hand placement writes these)
// The UV lamp on the collarbone (orders U0 / U1, [UVLAMP]; hidden switches, part of the vest - vest_enable off = no lamp either)
extern bool  UvLampEnable;        // uv_lamp_enable   - the lamp model at the collarbone; grip it with an empty hand = the UV lamp selected
extern bool  UvLampProbe;         // uv_lamp_probe    - U0b: log where the game's UV light is while it is on. DEFAULT OFF
extern bool  UvLampMoveTry;       // uv_lamp_move_try - U0b: the probe puts the light on the hand for 1 s, once per switch-on (max 6)
extern bool  UvLampInHand;        // uv_lamp_in_hand  - on: the lamp goes into the hand; off: headlamp style (it stays on the collarbone, the beam follows the head)
extern bool  UvLampWrap;          // uv_lamp_wrap     - WEAPONS UL1 (default on): the lamp in the game's baton grip, the fingers round the barrel
extern bool  UvLampFlip;          // uv_lamp_flip     - the torch model turned end for end (its lens at the mesh's -Z)
extern float UvLampReach;         // uv_lamp_reach_m  - how close the hand must be to take it
extern float UvLampOff[3];        // uv_lamp_dx/_dy/_dz - the holster editor's move from the left collarbone default

// A slot's centre in the left-chest body frame (+X right +Y up +Z behind): the grid (spread / top / gap / front) + its own offset.
void VestSlotCentre(int slot, float out[3]);
void VestSlotGridCentre(int slot, float out[3]);
// The nearest slot to the hand and its distance (any thread) - the release log. -1 = no pose.
int VestZoneDebug(int hand, float local[3], float* nearest);    // vest_medkit_hold_ms - trigger hold that heals

// The vest slot the hand is in (game hand: 0 right, 1 left), -1 none. Any thread.
int VestZoneOf(int hand);
// An EMPTY vest slot the hand is in, -1 none - lidhand's stow of a carried world item. Any thread.
int VestFreeZoneOf(int hand);
bool VestCarriedIsMedkit(int hand);   // the hand carries a loose medkit (lidhand: the waist pouch takes it)
// lidhand: a carried world item was stowed at a vest slot (game thread). mesh may be null.
void VestOnStowed(int hand, int zone, int id, const char* mesh);
// lidhand: the carried loose item the vest asked to use was taken (entry 0 = not identified). Game thread.
void VestOnCarriedTaken(int hand, uintptr_t entry);

// Pad thread, every poll, per hand: true = this grip press is the vest's (no R1 / L1 to the game). blocked = another layer owns it.
bool VestPadOwns(int hand, bool blocked);
// Pad thread: VestPadOwns' verdict for this hand's current press (called AFTER it in the same poll) - the left hip pouch yields to it.
bool VestOwnsPress(int hand);
// Pad thread, after ThrowablePadByte: the heal tap (D-pad down) and the use pulse (L2) the game tick asked for.
void VestPadByte(unsigned char* p, bool gameMenu);
// The UV lamp: AFTER every L2 rule (ovr2xr.cpp, after GrappleRopePadByte): holds L2 off from a lamp let-go until the button is
// released (the light goes off, the hook does not fire), and remembers what the game got (the probe's "on").
void VestPadL2Final(unsigned char* p, bool gameMenu);
bool UvLampNear(int h);   // pad: the hand is at or just beside the collarbone lamp - its trigger is never the grapple there
int UvLampHeldBy();   // the hand holding the UV lamp, -1 none
extern bool UvLampBeamHand;          // uv_lamp_beam_hand - the beam's pitch follows the lamp hand while it is held. DEFAULT ON
bool UvLampAimPitch(float* deg);     // the lamp hand's pointing pitch (deg, up +) while the lamp is held; false = not held, or the beam itself is ours (UL3)
extern float UvLampTilt;             // uv_lamp_tilt_deg - the lens leans from the thumb's side of the fist (0) to the fingers (90)
// Throwable layer (pad thread): a vest throw is live -> the inventory item it selected, and whether the right hand counts as "at the
// hip" (until the throw readies: always; after: the hand on the vest = put back).
bool VestThrowFeed(uintptr_t* entry, bool* inZone);
// The hand is near the body (within VestBodyStowM of a vest / belt slot; slowerMps > 0: and moving slower than that): a loose item or a
// readied throwable let go there goes into the inventory (physics fork test 2).
extern float VestBodyStowM;
bool VestNearBody(int hand, float slowerMps);
// Any thread: the live vest throwable was drawn by the LEFT hand (boneblend hides the game's right-hand copy of it).
bool VestLeftThrowActive();

// The hand holds / uses / throws a vest item (any thread).
bool VestHandBusy(int hand);

// Game thread, the local player's visual tick.
void VestGameTick(uintptr_t player, void* vis);

// ===== THE WEAPON SLOTS ON THE BODY MODEL (Jay after test vest-13) =====
// The four weapon slots (0 left shoulder, 1 right shoulder, 2 left thigh, 3 right thigh) live on the body model like the vest: the
// shoulders on the chest bone (body axes), the thighs on their thigh bones. The grab zone and the stored weapon's model are in the
// same frame, so the hand reaches exactly where the weapon hangs. Moved by hand in HOLSTER EDIT (markers on empty slots).
extern float WeaponSlotPos[4][3];   // weapon_slot_{ls,rs,lt,rt}_x/_y/_z - the slot in its frame (metres); all 0 = the default
// Game thread, each tick BEFORE VestGameTick: frames, the hand distances (published), the editor, the markers.
void BodyHolsterTick(uintptr_t player, void* vis);
// Pad thread: each slot's distance from the hand's drawn holder (metres, -1 unknown). false = no fresh measurement (250 ms).
bool WeaponSlotDistances(int hand, float d[8]);   // weaponholster::kSlots
// test 33: the vest spot(s) a pistol slot (4..7) shares hold no vest item (any thread). True for the other slots.
bool VestPistolSpotFree(int weaponSlot);
// Game thread, at a STORE, before the hand is emptied: how the weapon hangs - the hand's grip at the slot, its twist kept, the blade
// / barrel turned to point down (shoulders: down the back; thighs: down the leg). itemType 10..17 = melee (blade along the holder's
// +Y), else the holder's +Z. false = the default hang is used.
bool WeaponSlotHangAt(int slot, void* body, uintptr_t heldModel, int hand, int itemType);
// Game thread: the stored weapon model's relation on its parent bone (*bone) for the slot as it is now. false = frame not ready.
bool WeaponSlotRel(int slot, void* body, int* bone, float rel[12]);
// How the slot's weapon hangs, as 24 floats (rot 9, mhm 12, dp 3), for dlvr\holsters.txt. Get: false = the default hang. Game thread.
bool WeaponSlotHangGet(int slot, float v[24]);
void WeaponSlotHangSet(int slot, const float v[24]);
// Bumped when a slot moves or the body frame latches - a stored model's relation must be applied again.
long WeaponSlotVersion();

}  // namespace dlvr
