// physattach.h - B2 + S1 (docs/plans/2026-12-14-physics-joints-holds-skeletons.md 7.0, 7.2, 7.3, 8.3): the ATTACH RECORD and the TIP.
//   A grab: when a hand takes a corpse / a knocked-down body (bodygrab), the point under the palm ON THE SKIN BOX (test 35: never the
//   hitbox - it is 3-6 cm fatter than the flesh) is kept in that bone's frame; every update its world point follows the bone. MAIN's
//   hand pin reads it (PhysAttachHandPoint) so the drawn hand sits ON the flesh, not on the fat envelope.
//   A stab (S1): the layer's stab code asks PhysTipStab as a blade's tip enters a body - the one tip model (tip_logic.h) answers
//   pierce / stop / glance, the stab's record goes on the skin at its depth, and a pierce deals a little damage.
// The maths: bodyattach_logic.h / tip_logic.h (unit-tested). The bones: physbody.h. Plugin side (dlx_physics); game thread.
#pragma once
#include <cstdint>

namespace dlvr {

}  // namespace dlvr
namespace tip { struct TipRow; }
namespace dlvr {
// The weapon's own tip rows (tip_table.inc) by its NormMesh name: *rows = the first, returns how many (0 = none).
int PhysTipRows(const char* norm, const tip::TipRow** rows);

extern bool  PhysAttach;       // physics_attach      - the attach records + the hand point getter (B2). DEFAULT ON
extern bool  PhysTipModel;     // physics_tip_model   - a held blade lodges by the tip model (S1); off = the old speed rule. DEFAULT ON
extern float TipDamageScale;   // tip_damage_scale    - the little damage a tip that goes in deals (x; 0 = none). DEFAULT 1
extern bool  PlayerTipHurt;        // player_tip_hurt          - S3: a hand driven onto a sharp point too fast is hurt. DEFAULT ON
extern float PlayerTipDamageScale; // player_tip_damage_scale  - x the damage (4-30 at 1.0). DEFAULT 1
extern bool  PhysBodyDrag;         // physics_body_drag        - B4: the hand drags the WHOLE ragdoll (replaces the spring). DEFAULT ON
extern float BodyDragMaxN;         // body_drag_max_n          - the player's pull at most (N). DEFAULT 700 (a 90 kg body weighs 883)
extern float BodyDragHz;           // body_drag_hz             - how fast the body closes on the hand. DEFAULT 3

// B2 getter for MAIN's hand pin. Any thread. side: 0 RIGHT, 1 LEFT (BodyGrabHandPin's order). The grabbed point ON THE SKIN, in the
// world now (follows the bone), and the skin's outward normal there; *bone = the archetype's script bone. False = no record for that
// hand (no grab, a live enemy - bodygrab hands only corpses / limbs to it, physics_attach off, or the body's bones unreadable): the pin
// keeps its own point.
bool PhysAttachHandPoint(int side, float pos[3], float nrm[3], int* bone);

// B4 for MAIN's bodygrab (any thread). side 0 RIGHT / 1 LEFT. True = physics drives this hand's grabbed ragdoll (all its bodies, at the
// skin point): bodygrab must NOT push its own spring force that update (it keeps the grab, the pin and the let-go). False = bodygrab
// drives as before (physics off / physics_body_drag off / no record / the drive broke past body_drag 0.9 m).
bool PhysAttachDrives(int side);

// S1, the layer's stab code (stabstick.cpp), game thread, as a held blade's tip enters a body. tip: the tip's world point; axis: the
// way it points (hand -> tip); vel: the tip's velocity (m/s); mesh: the weapon's mesh name; itemType: the held item type.
// Returns the tip verdict (tip::Verdict: 0 away, 1 glance, 2 stop, 3 PIERCE - lodge it), or -1 = no verdict (off, the bones unreadable:
// keep the old rule). out[9]: depth m, damage dealt, energy J, needed J, angle deg, the skin's script bone (-1 none), 1 = the tip was a
// HEAD POINT (a pick's point off its haft: never "cuts through"), the tip row used (-1 = none: the caller's tip); out[8] (test 39 on, the caller passes 9): the force that pulls
// this lodge out, N (tip::PullOutN of the tip and the depth; 0 = no pierce). The tip itself: the
// weapon's own tip rows (tip_table.inc) through its Holder - the one nearest the skin; the caller's tip / axis only without a row.
int PhysTipStab(int hand, void* ai, const float tip[3], const float axis[3], const float vel[3], const char* mesh, int itemType, float* out);

// B3, the layer's stab code, game thread: a DroppedItem stuck in `ai` on element parentElem (the engine's own parent element) - its
// shaft from the game's stick record: the buried tip, the unit way OUT of the body, the depth in the bone (m). origin: the item's world
// origin (picks which stick point the game used). kind: arrowpull::KindOfMesh (1 arrow, 2 bolt). False = no sane record (not stuck by
// the game's hit, another build, a fault): the caller keeps its origin rule. Logs one [ARROWPULL] SHAFT line per item.
bool PhysArrowShaft(void* obj, void* ai, int parentElem, const float origin[3], int kind, float tip[3], float out[3], float* depthM);

// Plugin: physworld's tick, game thread, once per player update.
void PhysAttachTick(uintptr_t player);

}  // namespace dlvr
