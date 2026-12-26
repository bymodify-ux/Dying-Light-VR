// Round A of the physics combat plan (docs/plans/2026-12-12-physics-combat-plan.md): impact damage.
// Every movable physics body near the player is watched; a fast prop / thrown body that meets a live enemy, or an enemy the player
// handled that is slammed into the world, deals damage by its kinetic energy and staggers / knocks down by its momentum - through the
// game's own hit (pushgrab.cpp's PushGrabImpactHit). Rules: impact_logic.h. Game thread.
#pragma once
#include <cstdint>

namespace dlvr {
extern bool  ImpactDamage;            // impact_damage           - master (DEFAULT ON)
extern float ImpactDamageScale;       // impact_damage_scale     - damage per joule above the floor
extern float ImpactMinJ;              // impact_min_j            - the energy floor
extern float ImpactCap;               // impact_cap              - one impact's damage at most
extern float ImpactStaggerMomentum;   // impact_stagger_momentum - kg m/s for a stagger
extern float ImpactKnockMomentum;     // impact_knock_momentum   - kg m/s for a knock-down
extern float ImpactSlamDvMps;         // impact_slam_dv_mps      - speed lost in one step that counts as a slam

void ImpactTick(uintptr_t player);
// The player touched obj (held / threw / shoved / knocked it): its impacts are the player's for the linger (PLANCK's 5 s).
void ImpactNoteTouch(const void* obj);
// PX1: it still moves from the player's push (no new touch) / an explosion or a zombie has just moved it: until the player touches it again, no x-ray
void ImpactNoteMoving(const void* obj);
void ImpactNoteOthers(const void* obj);
// PX1: a prop's hit that did damage asks for the x-ray. at = the place on the enemy, vel = the prop's way, mps = the closing speed. Returns what became of it.
const char* ImpactXray(void* player, void* enemy, void* prop, const float at[3], const float vel[3], float mps);
// R3: is what obj does now the player's doing (held, or touched in the last 5 s)? And: obj's hit on this enemy was dealt already, by its points.
bool ImpactIsPlayers(const void* obj);
void ImpactDealt(const void* obj, const void* enemy);
}  // namespace dlvr
