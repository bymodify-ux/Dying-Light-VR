// physdmg.h - PHYSICAL DAMAGE, PD-1 melee (physdmg_logic.h has the rules; docs/plans/2026-12-13-physical-damage-plan.md the plan).
//
// Every held weapon gets a SHAPE PROFILE (handle / blunt faces / edges with their facing / points) built from its own model - the oh_
// hit-volume elements read at runtime (thickness included, so a thin plate is told from a thick head), else the blade table's boxes -
// and a mass (the engine's body mass once a dropped copy was weighed, else its boxes x material density). Each frame swing.cpp hands
// over the weapon's Holder matrix; at the game's hit call the leading feature's real contact speed, the effective mass about the grip
// and the strike kind (cut / blunt / stab) give a damage number.
//
// DELIVERY: the game's own hit still lands (gore, dismemberment, durability, XP, reactions) carrying our number: the enemies near the
// weapon have their health read before and after the hit call; the drop measured at a known multiplier calibrates the item's game
// damage per hit, and later hits carry multiplier = physical / calibrated. Game thread only.
#pragma once
#include <cstdint>
#include "bladeline_logic.h"
#include "physdmg_logic.h"

namespace dlvr {

extern bool  PhysicalDamage;        // physical_damage
extern float PhysicalDamageScale;   // physical_damage_scale
extern float PhysicalArmKg;         // physical_arm_kg - the arm behind a blow (strength scales this later)
extern bool  PropSpikeStick;        // prop_spike_stick - a prop that lands spike-first deep enough stays in the body

// Each frame with a melee weapon drawn (swing.cpp's blade line): the weapon's model, its blade-table row (null = none), the Holder
// world 3x4 and the grip point.
void PhysDmgTrack(int hand, const void* model, const bladeline::BladeRow* row, const bladeline::BladeBox* boxes, const float holder[12],
                  const float grip[3]);
// Around the game's hit call: the multiplier this hit carries (baseMul = the caller's own, e.g. the one-handed two-hander falloff) ...
float PhysDmgBeginHit(int hand, uintptr_t item, float baseMul);
// W2: < 0 = make no hit call now: this weapon's CONTACTS decide, and none asks for one.
// ... and after it: the measured drop calibrates the item, the hit is logged.
void PhysDmgEndHit(int hand);

// W2 (weaponbody.cpp): a contact was judged - this is its ONE damage. The game's own hit carries it when a swing is on (PhysDmgBeginHit
// answers with it, and with "no call" for anything that touches nobody); without a swing, or when that hit finds no one within kOrderMs, the
// game's collision hit does (PushGrabImpactHit, as a thrown prop's). Never both. origin: where the blow comes from.
void PhysDmgContact(int hand, void* ai, int id, const physdmg::Strike& st, const char* kind, const char* bone, const float origin[3]);
void PhysDmgContactTick(uintptr_t player, int hand);   // each update the weapon is judged
physdmg::StrikeCfg PhysDmgCfg();
// F1 (weaponbody.cpp): a bare closed fist met this enemy: ONE damage, by its energy. The game's own fist hit carries it, of either hand; if no
// swing reaches it within kOrderMs, the collision hit does. WeaponBodyPunched is told what it took.
void PhysDmgPunch(int hand, void* ai, int id, float mps, const char* bone, const float origin[3]);
// F2 (weaponflight.cpp): what flies hit this enemy: the damage of its energy on the same scale as a swing's, by the collision hit. Returns it (game
// health); *took = what it cost (< 0 = not readable).
float PhysDmgFlightHit(uintptr_t player, void* ai, const physdmg::Strike& st, const float origin[3], float* took, const char** why);
float PhysDmgPunchDamage(float mps);      // what a punch of this speed takes, in game health
float PhysDmgHealth(void* ai);            // the least of its body's and its head's and limbs' health; < 0 = not readable

// The held weapon's / a mesh's sharpness from its profile: 1 has an edge or a point, 0 blunt only, -1 no profile yet.
int PhysDmgHeldSharp(int hand);
// 1 = the weapon in this hand has something to bat a grenade with (batmagnet_logic.h Bats, by its catalogue family), 0 = not, or not known.
int WeaponBats(int hand);
int PhysDmgMeshSharp(const char* normMesh);
// A profile by mesh (null = none built yet) - the prop index's weapons.
const physdmg::Profile* PhysDmgProfileOfMesh(const char* normMesh);
// What a weapon (guns too) weighs: its profile's mass, else the catalogue's by mesh; 0 = unknown.
float PhysDmgMassOfMesh(const char* normMesh);
// The engine's body mass of a weapon seen dropped in the world (the prop index weighs it): the profile's mass from then on.
void PhysDmgNoteMass(const char* rawMesh, float kg);

// A PROP's shape (Jay: "A barrel may have spikes on it"): built once per mesh from the prop's model elements (spikes, nails, blades by
// shape or by name). Null = unreadable.
const physdmg::Profile* PhysDmgPropProfile(void* obj, const char* mesh);
// A prop flying into an enemy at vel (world, m/s), mass kg: the part that leads (kind = physdmg::FeatType), the damage factor relative
// to a blunt hit of the same energy (an edge / point square-on > 1), how deep its point / edge would go into flesh (m) and the leading
// part's world position. False = no profile (a plain blunt hit).
bool PhysDmgPropStrike(void* obj, const char* mesh, const float vel[3], float mass, int* kind, float* factor, float* fleshDepth,
                       float tipWorld[3]);

// A model's surface materials (IModelObject::GetSurfaceParams): logs the raw table once per mesh (the layout is unconfirmed - test 28
// names it). Returns the count, -1 unreadable.
int PhysDmgSurfaceProbe(void* model, const char* mesh);

}  // namespace dlvr
