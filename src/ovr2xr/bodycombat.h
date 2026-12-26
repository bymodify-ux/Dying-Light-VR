// Round B of the physics combat plan (docs/plans/2026-12-12-physics-combat-plan.md): the body as a weapon. The player's forearms,
// hands and (with foot-role trackers) shins and feet meet the tracked enemies' bones (handcoll.cpp) - every enemy, the large ones as
// HEAVY - and a fast contact lands: damage by the limb's energy (the impact core), and the game's own reaction chosen by the bone that
// was hit: a flinch to the head, an arm knocked aside, a stagger, a leg sweep (knock-down + the ragdoll carried along the sweep). Rules:
// bodycombat_logic.h. Game thread (boneblend.cpp HookTail, after PushGrabTick).
#pragma once
#include <cstdint>

namespace dlvr {
extern bool  BodyCombat;       // body_combat      - master (DEFAULT ON)
extern float StrikeMinMps;     // strike_min_mps   - a limb this fast into a bone strikes it
extern float SweepMps;         // sweep_mps        - sideways speed through a calf that takes the legs
extern float HeavyStrikeMul;   // heavy_strike_mul - the large enemies need this much more, and are never swept

void BodyCombatTick();

// F1 (plan section 11): what a hand is for an enemy now. 0 = no bare hand (a weapon, prop, vest item, magazine, charge or body in it, on the other
// hand's weapon, climbing, grabbed), 1 = an open hand: it slaps and shoves, 2 = closed (the grip held): a FIST, whatever the other hand does. Game thread.
int HandFree(uintptr_t player, int hand);    // the same, also while the gravity glove has hold of something
int FistState(uintptr_t player, int hand);   // 0 right, 1 left
}  // namespace dlvr
