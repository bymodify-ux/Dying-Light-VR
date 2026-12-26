// propstab.h - held piercing weapons and props (PHYSICS, 2026-12-15). P1: a point or an edge driven into a prop that takes one STAYS in it:
// the drawn hand (and the weapon in it) rides the prop while the real hand moves on, and it comes out only by the pull-out force along the
// way it went in (arrowpull::PullCheckN, the same rule as for bodies - lodge_logic.h). What goes in, how deep and how hard it holds is
// decided by the struck part's material (propstab_logic.h). Runs in the physics plugin, from HeavyPropTick. Game thread.
// Hand index: 0 = RIGHT, 1 = LEFT.
#pragma once
#include <cstdint>

namespace dlvr {

// P2: while it is in, hand and prop are one rigid link through the blade (lever_logic.h): the hand's force at the entry plus its torque over
// the lever arm, the wrist's twist as a couple. Only forces - the prop's position is never set. Sideways it comes out only past the
// material's snap-out torque.
extern bool  PropStab;             // prop_stab             - DEFAULT ON
extern bool  PropLever;            // prop_lever            - DEFAULT ON
extern float PropLeverTorqueMax;   // prop_lever_torque_max - Nm, one hand. DEFAULT 120
extern bool  PropStabLevelProbe;   // prop_stab_level_probe - W1, LOG ONLY: a sharp tip moving in with no prop near: the level's mesh and surface id within 12 cm of it. DEFAULT ON

// P3: let go while lodged = the weapon stays in the prop and rides it; taking hold of it again levers on. The LAYER keeps the weapon
// (stabstick.cpp's stuck list, the engine's attach); this record carries the lodge across.
extern bool  PropStabLeave;        // prop_stab_leave       - DEFAULT ON
struct PropLodge {
    void* prop = nullptr;          // null = no prop (a body's lodge)
    int   id = -1;                 // check it alive before any call on prop
    float entryL[3] = {}, outL[3] = {};   // in the prop's own frame
    float pullN = 0.0f, snapNm = 0.0f, depthM = 0.0f;
    char  mesh[64] = {}, what[64] = {}, part[32] = {};   // the prop's, the weapon's, the struck part
};
bool PropStabRecord(int hand, PropLodge* out);          // the hand's live lodge, at the let-go (false = none, or prop_stab_leave off)
bool PropStabResume(int hand, const PropLodge* rec);    // an empty hand closed on the weapon of rec: hold it, lever on (false = not possible)
int  PropStabWorldState(int hand);                      // of a resumed hold: 1 holding, 2 it came out (said once: take it into the hand), 0 over
void PropStabEnd(int hand, const char* why);            // the hand let go of a resumed hold

void PropStabReset(const char* why);       // heavy_props off / no player: every hold ends (a weapon in the hand stays there)
void PropStabTick(uintptr_t player);       // before the weapon bodies (heavyprop's ToolTick): a tip that goes in strikes no blow
bool PropStabLodged(int hand);             // this hand's weapon is in a prop: grip, shove and weapon-body code stand down for it
bool PropStabLodgedIn(int hand, const void* obj);
bool PropStabHandPin(int side, float pos[3], float rot[9]);   // the drawn grip on the prop (HeavyPropHandPin asks it first). Any thread.

}  // namespace dlvr
