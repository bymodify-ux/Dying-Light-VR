// propindex.h - THE PROP INDEX: one shared, background-built map of the movable props around the player (propindex_logic.h has the
// rules and the why). Replaces each feature's own radius scan of "whatever is near the hand" (heavyprop's hand candidate and its 10 m
// known-object scan, physworld's light-prop grab). Game thread only (fistswap's update, before HeavyPropTick).
#pragma once
#include <cstdint>

namespace dlvr {

extern bool PropIndex;   // prop_index: the index runs and its users ask it (off: every user falls back to nothing - no props grabbed)
// REAL WEIGHTS (propcatalog_logic.h, Jay 2026-12-13): every catalogued prop's engine body gets its real-life mass and centre of mass, so the
// game's own physics (zombies running into it, blasts, falls) and our hands push the same weight. A plain bool until MAIN gives it a
// settings row (prop_real_mass, default on).
extern bool PropRealMass;

struct PropHit {
    void*    obj = nullptr;
    int      id = -1;
    unsigned kind = 0;          // propidx::Kind
    float    dist = 0.0f;       // from the query point to the prop's world box (0 = inside)
    float    closest[3] = {};   // the box's point nearest the query point
    float    mass = 0.0f;       // kg (running: the body's; frozen: guessed from the box - massGuessed)
    bool     massGuessed = false;
    float    wmn[3] = {}, wmx[3] = {};   // world box
    float    lmn[3] = {}, lmx[3] = {};   // local box (the shape)
    const char* mesh = "";      // valid until the next PropIndexTick
    const char* cls = "";
    bool        real = false;   // mass is the catalogue's real-life figure (propcatalog_logic.h), not the engine's / a box guess
    unsigned char mat = 0;      // propcat::Mat
    float       comUp = 0.0f;   // the centre of mass along local up, a fraction of the half-height
    short       family = -1;    // the inventory family (propphys_table.inc kPpFamilies; -1 = none)
    unsigned char src = 0;      // where the real weight came from: 0 none, 1 the inventory's mesh row, 2 its name tokens, 3 the old catalogue
    bool        movable = true; // false = its family is FIXED (wall-mounted, bolted) or it is anchored: never a grab / push target
    bool        anchored = false;   // F1: part of the level (a Spikes object stands through it, propguard.h): never moved by anything of ours
};

// One update: one sweep query, at most a budget of new objects classified, running props' boxes refreshed, the grid rebuilt.
void PropIndexTick(uintptr_t player);
// The props whose world box lies within r of p, nearest first (at most max). kindMask = propidx::Kind bits. Returns the count.
int PropIndexNear(const float p[3], float r, unsigned kindMask, PropHit* out, int max);
// A prop's entry (by object): false = not indexed. mesh / cls as PropHit.
bool PropIndexGet(void* obj, PropHit* out);
// its real weight on the engine's body NOW (game thread): a grip that just woke a frozen prop must not size its hold for the engine's own
// mass (test 43: a bucket held as 0.6 kg became 5 kg 20 ms later)
void PropIndexWeighNow(void* obj);
// A prop just changed state (woken / frozen by us): re-read its physics and box on the next update.
void PropIndexTouch(void* obj);
// F1 (propguard.cpp): this prop was just found to be anchored.
void PropIndexMarkAnchored(void* obj);
// R1 (propguard.cpp): its rebar goes with it now - an ordinary prop again.
void PropIndexUnanchor(void* obj);
// Why an object is or is not a prop (a log line's tail): its class, mesh, the physics probe (read / pending / running), its box and the
// index's verdict. For a squeeze that found no prop - test 28d: the floor crate Jay squeezed was never in the index. Reads only; any thread
// the probe is safe on (the game thread).
void PropIndexExplain(void* obj, char* out, int n);
// The real-life mass of an indexed prop (kg), 0 = not indexed / not catalogued. For impact.cpp, physworld.cpp: damage and throws.
float PropIndexRealKg(void* obj);
// The fastest a person throws this mass (m/s) - propcat::ThrowSpeedCap. physworld's light-prop throw must cap the release speed with it
// (a full propane tank is a lob, not a missile).
float PropThrowSpeedCap(float kg, bool twoHands);
// How an indexed prop can be held, from its inventory family and its mass (propphys::HoldFor): 0 one hand, 1 two hands, 2 PUSH / TIP ONLY
// (too heavy to lift: test 29's 140 kg cylinder). -1 = not indexed.
int PropIndexHoldOf(void* obj);
// ==== P1: THE CONTRACT WITH PHYSICS (propphys_logic.h kPropPhysApi = 1; additions only from here) ====
// Units: kg, m, m/s, kg m^2. "Local" = the prop's own frame (its local extents' axes, y up as placed). All game thread (the index's).
struct PropPhysInfo {
    int api = 1;                 // propphys::kPropPhysApi
    int family = -1;             // the inventory family (-1 = none: box-only numbers)
    const char* key = "";        // family key, "" = none
    const char* label = "";
    bool real = false;           // kg is the real-life mass (written into the engine) - false: the engine's own or a box guess
    bool massGuessed = false;    // a frozen prop's box guess (its physics never ran)
    float kg = 0;
    float com[3] = {};           // the centre of mass, local (m)
    float inertia[3] = {};       // principal moments about com along the local axes (kg m^2), from the family's parts
    float lmn[3] = {}, lmx[3] = {};   // the local box (m)
    int hold = 0;                // 0 one hand, 1 two hands, 2 push / tip only (propcat::Hold)
    float throwOne = 0, throwTwo = 0; // the release-speed cap (m/s), one / two hands = PropThrowSpeedCap(kg, ...)
    int cls = 0;                 // propphys::Cls: 0 loose, 1 carry, 2 heavy, 3 fixed, 4 breakable, 5 vehicle part
    unsigned flags = 0;          // propphys::kPF_* of the family
    int confidence = 2;          // 0 measured, 1 catalogue, 2 estimate
    const char* mesh = "";       // valid until the next PropIndexTick
    const char* gameClass = "";
};
// One prop's physics. false = not indexed (or destroyed).
bool PropIndexPhys(void* obj, PropPhysInfo* out);
struct PropContactInfo {
    int family = -1;
    float kg = 0;
    float local[3] = {};         // the contact in the prop's local frame (m)
    float effMass = 0;           // the mass the prop "feels" like at this point along worldDir (kg; the whole kg without a direction)
    int part = -1;               // kPpParts index (-1 = no family / no parts: material unknown)
    int role = -1;               // propphys::Role (shell, lid, handle, screen, contents ...)
    const char* partName = "";
    const char* material = "";   // a MATERIALS name (the shared vocabulary with WEAPONS)
    int surface = 0;             // the game's surface id (surface_id.def order)
    float hardness = 0, restitution = 0, friction = 0;
    float partMass = 0, share = 0;   // the struck part's kg and share of the prop
    float dist = 0;              // the point's distance outside the part's region (m)
    bool brittle = false;
    unsigned flags = 0;          // the part's kPF_* (pierceable, hazard, handle, breakable, sharp ...) + the prop's breakable / explosive / flammable / conductive
};
// The part a world point on the prop hits, its material, and the effective mass along worldDir (may be null). false = not indexed /
// destroyed / its transform unreadable.
bool PropIndexContact(void* obj, const float worldPt[3], const float worldDir[3], PropContactInfo* out);
// One log fragment for an [IMPACT] line: "prop '<mesh>' <family>, <kg> kg REAL | part <part> of <material>". 0 = not indexed.
int PropIndexDescribe(void* obj, const float worldPt[3], char* out, int n);

// An explosive prop (its family has a game blast, explodingobject.pre) found destroyed: where, and the game's blast range and strength.
struct PropBlast {
    float pos[3] = {};
    float rangeM = 0.0f, ratio = 0.0f;
    const char* preset = "";
    char mesh[48] = {};
    unsigned long long ms = 0;
};
// The blasts noted since the last call (at most max; the rest are dropped). Game thread (heavyprop's BlastTick).
int PropIndexTakeBlasts(PropBlast* out, int max);
// The momentum (N s) that blast gives a sleeping prop d metres from it (propphys::BlastWakeImpulse).
float PropBlastImpulse(const PropBlast& b, float d);

// ==== P2 ====
// WHAT A HAND IS ON WHEN IT IS NO OBJECT (test 30: "ON no object" - buckets, tyres, chairs and tables were level clutter). Six short rays
// out of p (the engine's ray, the player ignored); the first that hits LEVEL geometry is read as the game's SIMPLE OBJECT (a static
// instanced mesh): ILevel::GetSimpleObjects, the handle the ray's SCollision carries at +40, its id, mesh and skin (the vtable slots
// DynamicObjectsManager::ReplaceStaticByPtr uses: +0xC8 id, +0xD0 id -> handle - checked both ways before anything else is read, +0x80
// type, +0x88 mesh, +0x90 skin). And the game's swap list's verdict on that mesh + skin. LOG-ONLY research: nothing is changed.
struct PropLevelHit {
    bool level = false;          // a ray hit level geometry (no object owns it)
    bool simple = false;         // ... read as a simple object (the handle round-tripped through its id)
    int id = -1;
    unsigned long long handle = 0;
    int surf = -1;               // SCollision +56 (a small number; the surface id is suspected)
    char mesh[64] = {};
    char skin[48] = {};
    int dyn = -1, dynOther = -1;  // kPpDynObjs rows: for this skin / another skin only (-1 none); a row's scope 2 = OUR declaration
    const char* why = "";        // why simple is false
    float gap = 0.0f;            // P3: how far from p the level surface is (m, the nearest of 14 rays, refined to ~1 cm)
    float point[3] = {};         // ... and where
};
// P3: 14 rays (the axes and the diagonals) out to maxM (<= 0.5 m); the NEAREST level surface wins.
bool PropIndexLevelAt(uintptr_t player, const float p[3], PropLevelHit* out, float maxM = 0.30f);
// one line about it: "static mesh 'bucket_a' skin 'default' (simple object #812) - the game's swap list: ..."
void PropIndexLevelExplain(uintptr_t player, const PropLevelHit& h, char* out, int n);

// WEIGHED DOWN (test 30, MAIN: "weighed down = climbable"): the props resting on obj (stacks of stacks, propphys::StackedKg over the index's
// world boxes and masses). Returns the kg on top (0 = nothing / not indexed); *count = how many props; *ownKg = obj's own mass.
float PropIndexStackedKg(void* obj, int* count, float* ownKg);

// ==== P3 ====
// STATIC CLUTTER BECOMES A PROP (test 32 plan, PROPS 2): the game's own swap (DynamicObjectsManager::ReplaceStaticByPtr, found in gamedll at
// the first call by its log string and the unwind table; the manager through the code that reaches it, checked by its RTTI name) on the
// simple object a level hit read. Forced (the game's force bit 0x40 + player contact): a mesh + skin the game's list or OUR clutter list
// declares becomes its physics class; anything else the game refuses ("doesn't have matching TargetClass") and this returns false.
// The index sweeps the spot for the new object over the next 0.3 s. Game thread. *why = a short reason when false; "" = nothing new to tell (it is
// swapped already, or was refused less than 3 s ago - BK2: a refusal is asked again, a swap is not).
bool PropIndexSwapStatic(uintptr_t player, const PropLevelHit& h, const char** why);
// BK1: a hand's swap worked: what stood on that static and has lost its support comes loose too (prop_stack_loose; off = only told). [PROPS] STACK
extern bool PropStackLoose;
void PropIndexStackTaken(const PropLevelHit& h);
// whose declaration the hit's mesh + skin has: 0 / 1 the game's, 2 OURS (the clutter list), -1 none
int PropIndexDynScope(const PropLevelHit& h);
// P16 (round 17b): "OUR clutter list" / "the game's swap list, map 'x'" / "NOT this map's swap list - only other maps' lists have it, map 'x'" for a row's scope. Game thread.
const char* PropIndexListText(uintptr_t player, int scope);
// P3 HANDLES: the handle part of obj nearest worldPt within maxM (the family's `handle` parts): its world point and name. False = none.
bool PropIndexHandleAt(void* obj, const float worldPt[3], float maxM, float outWorld[3], const char** partName);

}  // namespace dlvr
