// Stab-and-stick (test vest-23; Jay after test 22: "I ultimately want to be able to stab a bladed/sharp weapon into an enemy, let go
// of the weapon, and see the weapon sticking out of the enemy ... anywhere on the body. I'd like to see multiple blades sticking out of
// a zombie while it is still alive"). The game's own stuck thrown weapons are world items ATTACHED to a body element (handcarry refuses
// them for that reason); this does the same for a blade let go inside an enemy: it is dropped where the hand holds it and attached to
// the bone it went into, keeping its pose on that bone - it rides the animation, the stagger and the ragdoll. Reaching for it again
// (grip squeeze near its handle) detaches it, so the next press takes it like any world item. COST: nothing per enemy - only the body
// nearest the hand is read, and only at a let-go; the stuck list (<= 24) is checked 4 times a second.
#pragma once
#include <cstdint>
#include "propstab.h"   // PropLodge (P3)

namespace dlvr {

extern bool  StabStick;         // stab_stick          - master. DEFAULT ON.
extern float StabDepthM;        // stab_depth_m        - the blade's tip within this of a bone line counts as IN (metres)
extern bool  StabStickBlunt;    // stab_stick_blunt    - blunt weapons stick too
extern bool  StabTearOff;       // stab_tear_off       - X1b: one hand on a lodge is torn off when the body pulls away (the weapon stays in)
extern bool  StabDrag;          // stab_drag           - X1b: both hands on a lodge in a body that pulls away drag the player (1.5 m/s at most)
extern bool  StabTipRows;       // stab_tip_rows       - X1a: the weapon's tip rows decide at a let-go; a lodge whose hand is gone stays in
extern float StabPullReachM;    // stab_pull_reach_m   - a hand this close to a stuck weapon pulls it free on a squeeze

struct StabPick {
    void* body = nullptr;
    int   elem = -1;
    int   bodyId = -1;
    float boneD = -1.0f, hitD = -1.0f;
    char  bone[48] = {};
    char  mesh[64] = {};
    // L1: how it comes out again - the unit way out (world, at the pick) and the force along it; pullN 0 = no record (the default force)
    float outW[3] = {};
    float pullN = 0.0f;
    bool  inBone = false;
    float depthM = 0.0f;      // S2: how deep it sits along the blade (0 = not known)
    PropLodge prop;   // P3: prop.prop set = body is a PROP, with its lodge (propstab.cpp)
};

// Game thread, at a let-go: is the hand's melee weapon (type) stuck into the body nearest that hand? True fills pick.
bool StabStickPick(int hand, int itemType, StabPick& pick);
float StabStickLastGap();   // the last pick's blade-to-body gap (m; 9 = no body) - a point-blank let-go is no game throw
// Game thread: attach `dropped` (placed at world W) to pick's bone, keeping W. True = stuck (listed).
bool StabStickAttach(const StabPick& pick, void* dropped, const float W[12]);
// Is the hand's melee weapon a blade (a knife type, or a sharp mesh name; any melee with stab_stick_blunt)? Game thread.
bool StabStickHeldSharp(int hand, int itemType);
// Game thread, per update while a tossed blade flies at speed: an enemy within reach of it whose bone it is in -> stuck there and
// staggered. True = it hit (stuck or not) - stop testing it.
bool StabStickFlight(uintptr_t player, void* obj, const float pos[3], const float vel[3], int itemType);
// Game thread, per player update: forget stuck weapons that are gone; pull one free for a reaching hand.
// handEmpty / heldType per hand (0 right, 1 left): the item type held, -1 = none / fists. Game thread.
void StabStickTick(uintptr_t player, const bool handEmpty[2], const int heldType[2]);
extern float StabLodgeSpeed;    // stab_lodge_speed   - m/s a blade's tip enters a body at to LODGE (held)
extern float StabCutSpeed;      // stab_cut_speed     - a chop this fast cuts through (the game's own cut) instead
extern float StabPullSpeed;     // stab_pull_speed    - m/s the hand must pull back to free it (x2 in bone, /2 with both hands)
extern float StabLoseDistM;     // stab_lose_dist_m   - the hand this far from the lodged grip = the weapon is torn from the hand
extern bool  StabLodgeHold;     // stab_lodge_hold    - L1: a lodge stays in through the thrust and comes out by force along the way it went in,
                                //                      also when taken hold of again; off = test 40's rules. DEFAULT ON.
// The lodged hand's pin for boneblend (side 0 right): pos / rot = the grip pose on the bone; mode = kPinGrip. Any thread.
bool StabStickHandPin(int side, float pos[3], float rot[9], int* mode);
bool StabStickTakeWrench(int hand);                 // the lodge tore the weapon away: fistswap lets go of it inside (taken once)
void StabStickLodgeEnd(int hand, const char* why);
bool StabStickLodged(int hand);
// S2: the grip of a hand that just drove a blade in (a body or a prop) reads open in the jolt: for 250 ms after a pierce an opening counts
// only once it has lasted 200 ms (lodge_logic.h GripStays). down = the grip reads closed; the answer = treat it as closed. Game thread.
bool StabStickGripStays(int hand, bool down);
bool StabStickLodgePick(int hand, StabPick& pick);   // the live lodge's body / bone (test vest-26: a torn-away lodge stays where it lodged)
// L1 (c), game thread, at a let-go: the world pose the held weapon's dropped item must start in = exactly where it is drawn (either hand).
// False = the drawn Holder is not readable (W untouched).
bool WeaponDropPose(int hand, float W[12]);
// Spin a loose object's body (rad/s, world). False = its body is not there yet (try again next update). Game thread.
bool WeaponDropSpin(void* obj, const float w[3]);
// L1 (d): the one aim help (throwaim_logic.h) over the living enemies in sight. v (m/s) is turned when one is in the cone: true, and `said`
// names it. Watch = per update while a hand moves fast: remembers where the enemies were, so a walking one is led. Game thread.
void ThrowAimWatch(uintptr_t player, const float from[3], const float v[3]);
bool ThrowAimHelp(uintptr_t player, const float from[3], float v[3], char* said, size_t n);
bool StabStickFree(void* obj);          // lets a stuck weapon go where it is (the gravity gloves). False = not stuck, or it stays in
bool StabStickHolds(const void* obj);   // a weapon stuck in a body (never struck / grabbed by the live-object scan)

}  // namespace dlvr
