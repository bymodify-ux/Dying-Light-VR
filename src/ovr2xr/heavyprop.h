// heavyprop.h - Round C of the physics combat plan: heavy world objects (drums, propane tanks, gas cans, buckets, rocks, ladders...).
// Jay: "Your job here is to make it so that I can physically move these objects, while they are heavy, they are movable."
//  - UNFIX: an object placed with its physics not running (frozen until woken) is woken by the game's own path when a hand closes on
//    it (IPhysicsConfig::StartPhysics on its own config - what a physics object does when it appears with m_EnableOnAppear). Objects
//    with no physics config at all are level geometry: nothing to wake (logged as such).
//  - HOLD BY THE POINT: a hand holds the exact spot it closed on (heavyprop_logic.h PointGrip): lift one end of a tank and it pivots on
//    the other, push the top of a standing drum and it tips, drag a lying drum's rim and it spins, push an end sideways and it steers.
//    Each hand is capped (heavy_hand_force_n); a load past it sags the hand and slips away. Two hands = twice the strength - a second
//    player holding the other end is another pair of springs on the same body (each client applies its own).
//  - ROLL: round objects lying on their side in ground contact roll without slip (spin <-> travel), slowed by rolling resistance;
//    slopes, walls and bodies remain the engine's physics.
//  - CRUSH: a heavy body the player set moving counts as the player's while it moves (Round A's impact core, with a heavy floor of
//    heavy_impact_min_mps), and when it fells an enemy it rolls on through, keeping most of its momentum (RollThroughKeep).
//  - KICK: foot trackers shove props too (a kick on a drum tips / rolls it).
// Game thread (fistswap's tick) except the grip poll (pad thread). Hand index: 0 = RIGHT, 1 = LEFT (physworld's).
#pragma once
#include <cstdint>

namespace dlvr {

extern bool  HeavyProps;          // heavy_props            - master (DEFAULT ON)
extern bool  HeavyUnfix;          // heavy_unfix            - a grip wakes an object whose physics is not running
extern float HeavyLightMaxKg;     // heavy_light_max_kg     - up to this the centre hold (physworld) carries a prop; above, the point hold
extern float HeavyHandForceN;     // heavy_hand_force_n     - one hand's strongest pull
extern float HeavyGripReachM;     // heavy_grip_reach_m     - the hand to the object's surface
extern bool  HeavyRoll;           // heavy_roll             - round objects roll without slip
extern float HeavyRollResistance; // heavy_roll_resistance  - rolling resistance (x g)
extern float HeavyImpactMinMps;   // heavy_impact_min_mps   - a body of 40 kg+ hurts from this speed
extern bool  HeavyRollThrough;    // heavy_roll_through     - a heavy body that fells an enemy rolls on through it
extern bool  HeavyKick;           // heavy_kick             - foot trackers shove props

void HeavyPropTick(uintptr_t player);
// Pad thread, after physworld's grip poll: claim a fresh squeeze on a published heavy candidate; withhold that bumper while held.
void HeavyPropGripPoll(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1);
bool HeavyPropHandPin(int side, float pos[3], float rot[9], int* mode);   // boneblend's chain: the hand rides the held point (kPinGrip)
bool HeavyPropHandActive(int hand);                                        // the hand holds a heavy object now
// CLIMBING YIELDS TO PROPS (test 28d: a squeeze on a crate / barrel / tank became a climbing wall grip). True while this hand's palm is
// within reach (heavy_grip_reach_m + 3 cm) of an indexed, live, movable prop the hands can move: not a FIXED family, not a dropped weapon,
// at most 150 kg (a dumpster or a Jersey barrier stays climbable), no side longer than 2.5 m. Pure query of a flag HeavyPropTick sets each
// update (game thread); safe to read from any thread. Hand: 0 = RIGHT, 1 = LEFT. False when heavy_props / prop_index is off.
bool HeavyPropHandOnProp(int hand);
float HeavyPropHoldFromKg();                  // the grip takes props heavier than this: 0 with the joint hold (G2), else heavy_light_max_kg
// H2: a severed limb is held like a prop. Pad thread, every poll the limb search has one under this hand (looting.cpp; side 0 RIGHT / 1 LEFT): true =
// the next squeeze is the prop hold's, body grab leaves it alone. False = no joint hold: body grab takes it as before.
bool HeavyPropLimb(int side, void* limb);
void* HeavyPropHeldLimb(int side);                                         // the limb a hand holds that way, or null (bodygrab.cpp, for the camouflage gesture)
bool HeavyPropHoldsObject(const void* obj);   // G2: a hand has obj on the joint hold
float HeavyPropLightMaxKg();                                               // physworld's light-prop limit (60 when heavy_props is off)
// impact.cpp: obj (a tracked heavy body) hit `enemy`; knocked = it fell. Keeps the body's momentum through it (heavy_roll_through).
void HeavyPropOnHit(void* obj, void* enemy, bool knocked, float mass);
float HeavyPropReachOf(const void* obj);   // a known heavy object's half size (m) for the impact sweep; 0 = unknown

// ---- Round D: weight, feel and balance - more than a grip can free and move a heavy object ----
extern float HeavyWakeMomentum;   // heavy_wake_momentum - kg m/s a blow / a thrown thing must carry to wake a frozen object
extern bool  HeavyBlasts;         // heavy_blasts        - a blast (read from what it threw) wakes and shoves the frozen objects near it
// Every weapon's own physical body, read from its model's mesh elements (mods included): it strikes, presses and is held out of heavy
// objects; its mass is its weight class (a knife ~1 kg behind a blow, the rebar-concrete ~7 kg); both hands on it double the press.
extern bool  WeaponBodies;        // weapon_bodies
extern float WeaponStrikeScale;   // weapon_strike_scale - x the blow's impulse on heavy objects
extern float WeaponPressN;        // weapon_press_n      - one arm's press through a tool (0 = heavy_hand_force_n)
// physworld: a hand / held weapon (item type, -1 = empty) first touched a FIXED object at p (normal n toward the tool) moving at v.
void HeavyPropStrike(void* obj, const float p[3], const float n[3], const float v[3], int toolType, int hand);
// impact.cpp, each tracked flying prop each update: wakes a frozen object it is about to hit (the engine then does the collision).
void HeavyPropProjectile(void* obj, const float pos[3], const float vel[3], float mass, float dt, bool player);
// impact.cpp: a tracked body (not held, not an enemy) gained dv this update - the blast finder's input.
void HeavyPropNoteKicked(const float pos[3], const float dv[3], float mass);

// Grab-anywhere (regrip.cpp) reads the held weapon's body: its long axis and reach either side of a point, the model's world rotation,
// the posed parts. Game thread.
bool HeavyPropWeaponSpan(int hand, const float from[3], float axisW[3], float* amin, float* amax, uintptr_t* model);
bool HeavyPropModelRot(uintptr_t model, float R[9]);
// P1 (propstab.cpp): the offset heavyprop draws the hand's weapon with (false = none now); an object's world transform and its inverse.
bool HeavyPropPubCorr(int hand, float out[3]);
bool HeavyPropObjXf(void* obj, float W[12], float I[12]);
// any thread: this hand has hold of something of ours, or its squeeze is taken for it already: a prop, a limb, a cart, a thing on a head, a rebar, a tool that is stuck
bool HeavyPropHandTaken(int hand);
// G5 (proppush_logic.h): blasts by the side that faces them, the player's run, two steady palms. [PUSH]
extern bool PropBigPush;       // prop_big_push - DEFAULT ON (off = blasts push by distance only, and only what is frozen; palms press as before)
// the player pushes obj now, or ran into it a moment ago: H1 does not turn it back
bool HeavyPropPushed(const void* obj);
bool HeavyPropPressed(const void* obj);   // test 6 H2: HeavyPropPushed by the hands only (running into it is not counted)
// K1 (propkick.cpp): this impulse (N s) along dir, once; a frozen prop is woken for it. at = null: through its middle.
bool HeavyPropKicked(void* obj, const float at[3], const float dir[3], float J);
bool HeavyPropMeshName(void* obj, char* out, int n);   // the mesh the object is drawn with; false = not readable
// P2: the velocity of a point moving with the object's body, and its angular velocity (false = no running body); and: the player's hand is
// moving obj right now (its hits are the player's, the roll and the scan know it).
bool HeavyPropBodyMotion(void* obj, int body, const float at[3], float vel[3], float ang[3]);
void HeavyPropNotePlayer(void* obj, float mass);
// N2: this sleeping prop has fitting solids and heavyprop.cpp holds hands and weapons out of THEM: the game's own shape of it, mostly solid, stops nothing.
bool HeavyPropOwnsTouch(const void* obj);
int HeavyPropToolParts(int hand, float (*a)[3], float (*b)[3], float* r, int cap);

}  // namespace dlvr
