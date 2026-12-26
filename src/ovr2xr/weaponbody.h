// weaponbody.h - W1 + S1 (plan 2026-12-15-one-sword-one-rifle-one-hold.md): EVERY HELD WEAPON IS SOLID, guns included. One shape per
// weapon (a melee weapon's oh_ boxes + shaft, a gun's hull, else its model's element boxes) stops on two things:
//   bodies - hand collision's per-bone shapes of standing enemies, the ragdoll's hitboxes of fallen ones (weaponbody_logic.h);
//   the world - walls, fixed and frozen objects, loose ones too heavy to push, by sweeping the shape with rays (weaponworld_logic.h).
// physworld.cpp calls WeaponBodyStep once per hand per update and pins the hand by its result. Nothing here presses a trigger: a gun never
// fires from a contact. Game thread. Log: [WBODY]. Setting: weapon_body_contact.
#pragma once
#include <cstdint>

namespace wbody { struct Cap; }
namespace physdmg { struct Profile; }
namespace dlvr {

extern bool GunClub;             // gun_club (physsettings.inc) - W4
extern bool WeaponOwnBody;       // weapon_own_body (physsettings.inc) - W4
extern bool GunBash;             // gun_bash (physsettings.inc) - M5
extern bool WeaponBodyContact;   // weapon_body_contact (physsettings.inc)

// The first surface from -> to that stops a weapon (the caller leaves out what does not: enemies, what a hand holds, light loose things).
// n toward `from`; owner nullptr = the level.
using WeaponCastFn = bool (*)(void* ctx, const float from[3], const float to[3], float p[3], float n[3], void** owner);

// gp / gc / gripQpc = the controller's grip now (RigGripWorldRead), drawnHand = the drawn palm (RigDrawnHolderRead), pinned = physworld
// pinned this hand last update. 0 = this item has no shape (not handled here), 1 = free, 2 = held back: pin the palm at hand + corr, turning
// with the wrist (hand = where the palm will be next, the prediction the stop was solved for).
int WeaponBodyStep(uintptr_t player, int side, const float gp[3], const float gc[9], long long gripQpc, const float drawnHand[12], bool pinned,
                   int heldType, WeaponCastFn cast, void* ctx, float hand[3], float corr[3]);
// The weapon after the last step, as it is drawn: the Holder and its farthest point, the speeds the HAND gives them (0 for 150 ms after a
// draw, a hand-over or a tracking jump), its real weight, how far the world holds it back (m) and whether it is held by a weapon-stopping
// surface now. False = no shape in this hand.
struct WeaponTool { float a[3], b[3], va[3], vb[3]; float kg, dt, worldM; bool world; };
bool WeaponBodyTool(int side, WeaponTool* out);
float WeaponBodyKg(int side, float fallback);   // the held weapon's weight: the catalogue's, else fallback
// While something holds the weapon back its drawn speed is ~0, the blow's is the hand's: the Holder as the hand has it (damage reads
// this). False = not held back: use the drawn one.
bool WeaponBodyRealHolder(int side, const float drawn[12], float out[12]);

// ---- S2 + W2: one contact, one result (weaponcut_logic.h). Judged once, where the weapon touches: a touch, a blunt blow, a cut that goes
// as deep as its energy pays for, or a pierce. The damage goes out once, by physdmg.h's PhysDmgContact. ----
// A blade that sits in a body now (a thrust the tip model let in; an edge that stopped deep): the layer's stab code takes it and holds it.
struct WeaponStab {
    void* ai;
    int   id, elem;          // the body, the mesh element of the bone its HITBOX belongs to (never cloth or hair)
    char  bone[24];
    bool  edge;              // stopped by its edge, not a point
    float boneW[12], gripW[12];   // the bone and the grip pose of the DRAWN weapon, at the same moment (mtx34)
    float outW[3];           // the way out, unit
    float hitM;              // in the body along the blade, from the hitbox's surface
    float skinM;             // the tip to the skin: < 0 = under it
    float moreM;             // still to go in along the blade (its energy pays for it)
    float depthM;            // how deep it sits then, along the blade
    float mps, pullN;
    bool  hard;              // a head or a hook: it holds hard, and its swing carries on for longer
};
// Layer, game thread: -1 = this hand's weapon is not judged here (the old rule), 0 = nothing sits, 1 = one does (handed over once).
int WeaponBodyTakeStab(int side, WeaponStab* out);
// The bone with a hitbox of its own nearest p on any body, by its skin: element, name, p to the skin (m, < 0 = under it).
bool WeaponBodyBoneAt(void* ai, const float p[3], int* elem, float* skinM, char* name, int n);
// physdmg, for a swing's hit call near these enemies. True = no hit: the weapon's contacts decide (and none waits), it is a ghost, it has left
// the hand; or it is a bare fist (fist) that touched none of them.
bool WeaponBodyDecides(int side, void* const* ais, int n, bool fist);
// physdmg: this hand's hit took health from that enemy. [WBODY] counts the hits that had no contact (L3: the aim is none).
void WeaponBodyHit(int side, void* ai, bool fist);
// F1, physdmg: a punch has been dealt (took = the health it cost, < 0 = not readable; how = which hit carried it): its x-ray and its [FIST] line.
void WeaponBodyPunched(int side, void* ai, float took, const char* how);
// physworld, first thing every update for each hand: does it hold a weapon now? An empty one is swept as a fist.
void WeaponBodyHand(uintptr_t player, int side, bool weapon);
// F2 (weaponflight.cpp): the same shape for an item in the world. Frame = its Holder now, else its root (unit axes); caps (kMaxCaps) in it, 0 = not
// loaded yet. How long the edge at a point of that frame is (m).
bool WeaponShapeFrame(void* obj, float H[12]);
int WeaponShapeOf(void* obj, const char* norm, const float H[12], wbody::Cap* cap);
// M6: how near a model in the world (its root, as WeaponShapeFrame takes it) comes to the line a-b, from its surface (m). 9 = its shape is not known.
float WeaponShapeGap(void* obj, const char* mesh, const float a[3], const float b[3]);
float WeaponEdgeAt(const physdmg::Profile* pr, const float p[3]);
// L4 (Jay's rule 1): drawn inside something, the weapon collides with nothing until it is out. What is holstered never comes here at all.
bool WeaponBodyGhost(int side);

}  // namespace dlvr
