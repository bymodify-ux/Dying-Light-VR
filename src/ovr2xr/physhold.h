// physhold.h - a prop in the hand (plan "one sword, one rifle, one hold", section 3). The rules are physhold_logic.h.
//  G1 SAFE HANDS: a held prop and the player's own body do not collide (until it is let go AND clear of the body); a hand that closes to grip does not
//     strike; a hold point is on the object; [GRAB] logs the player's speed, the held prop, its gap to the body and the contacts between them.
//  G2 ONE HOLD: every prop, light or heavy, hangs on a joint of ours in the engine's solver (physjoint.h JointCreateDrive). heavyprop.cpp's grip is its
//     client (which prop, which point, waking it, letting go); the two old holds stay behind the switch and when the joint cannot be made.
//  G3 THE PALM LIES ON IT: the grip stays where the hand took it; the drawn hand lies flat on the surface there, or as PROPS' zone says where one is
//     under the hand (palmlay_logic.h), and stays so on the prop. The wrist is then read from the controller, not from the drawn hand.
// Plugin side, game thread (physworld's and heavyprop's ticks). Hand: 0 = RIGHT, 1 = LEFT.
#pragma once
#include <cstdint>

namespace dlvr {

extern bool  PropSafeHands;      // prop_safe_hands - G1. DEFAULT ON
extern bool  PropHoldJoint;      // prop_hold_joint - G2. DEFAULT ON (off = the light hold up to heavy_light_max_kg, the point hold above)
extern bool  PropPalmLay;        // prop_palm_lay - G3. DEFAULT ON (off = the drawn hand keeps the wrist's turn)
extern bool  PropCalmHold;       // prop_calm_hold - K2: two hands hold two places, ONE turn about the line between them. DEFAULT ON
extern float PropHoldTorqueNm;   // prop_hold_torque_nm - what one wrist can do (Nm); the pull is heavy_hand_force_n

// ---- G1 ----
// Who holds what: told by the grip and by physworld's light hold, at the start and (null) at the end.
void HoldNote(int h, void* obj, int id, int body);
// obj is in a hand, or left one less than 300 ms ago: nothing of ours strikes or shoves it.
bool HoldSpared(const void* obj);
bool HoldTaken(const void* obj);   // a hand holds obj NOW, or the container it lies in (HoldSpared goes on for 300 ms after the let-go)
// May this EMPTY hand strike or shove now? False while it closes to grip.
bool HandMayStrike(int h);
// The point of obj's real surface nearest the palm: the engine's rays against its collision, else its box / cylinder. gap = how far off it is (m).
// False = nothing of it is within `reach` (gap then says how far it is, if known). into = the way the surface lies from the palm (unit, 0 0 0 = unknown).
bool HoldSurfacePoint(uintptr_t player, void* obj, const float palm[3], float reach, float out[3], float* gap, const char** how, float into[3] = nullptr);
// Every update, whatever else is off: the player's collision with held props, [GRAB].
void HoldSafetyTick(uintptr_t player);

// ---- G2 ----
bool HoldByJoint();              // the switch is on and the engine's layout is the one it was written for
// Take obj's body at the world point `at` with this hand. noLift = push / tip only. False = no joint (the caller falls back).
bool HoldBegin(int h, void* obj, int id, int body, const float at[3], const char* mesh, float kg, bool noLift, const float into[3] = nullptr);
struct HoldNow {
    const char* ended = nullptr;      // not null: it is over, and why
    float pin[3] = {};                // where the palm is drawn
    bool  laid = false;               // G3: ... and how: rot = the drawn hand's world rotation. False = the wrist's own
    float rot[9] = {};
    float at[3] = {};                 // the held point (the body's)
    float gap = 0.0f;                 // m, the palm to the point
    float load = 0.0f;                // 0..1 of the hand's strength
};
void HoldStep(int h, HoldNow* out);
void HoldEnd(int h, const char* why);

}  // namespace dlvr
