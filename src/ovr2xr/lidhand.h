// lidhand.h - open top-lid containers by hand, items held until stowed (spec docs/superpowers/specs/2026-11-18-hand-open-lids-
// design.md; plan docs/superpowers/plans/2026-11-18-hand-open-lids-phase2.md; facts RESEARCH-NATIVE-LOOTING §12-§13). The decisions
// are lidhand_logic.h (unit-tested); lidhand.cpp reads the game, writes the lid bone, calls the game's own execute (+B9B930) and
// carries the game's own item objects on the hand (handcarry.h). Trace docs/traces/20261118_1711_hand_open_lids.md.
#pragma once

#include <cstddef>
#include <cstdint>

namespace dlvr {

extern bool DoorPushOpen;   // door_push_open - DEFAULT ON (WEAPONS DH1): a hand that goes into a shut door opens it (needs door_grip_open)
extern bool DoorGripOpen;   // door_grip_open - DEFAULT ON: a grip at a door's handle runs the game's own open / close

extern bool  LidByHand;     // lid_by_hand - the feature (needs vr_grip; NOT loot_by_hand - the camouflage poll installs the detour).
                            // Constant for the session: set once from LidByHandMenu in LoadLayerConfig (2026-12-04).
extern bool  LidByHandMenu; // lid_by_hand's settings-row / file value - applies at the next launch
extern bool  GunThrowEnable; // gun_throw_enable - 0: a gun is never thrown by the grip (melee and grenades unchanged). Live.
extern float LidOpenFrac;   // lid_open_frac - the open point as a fraction of the lid's own open angle (Tier D)
extern bool  DoorProbe;     // door_probe - D0 (test 6): log-only [DOORPROBE] lines on the game's doors / other triggers
extern bool  LidOpenAtGrab; // lid_open_at_grab - L1 (test 5): the game's open at the GRAB of a closed lid, the hand keeps the lid
extern bool  DiagPickupEquip;
extern bool VestStowProbe;
// The vest (vest.cpp): the inventory as entries / ItemIDs / stack counts. -1 = the snapshot failed. Game thread.
int LidInvList(uintptr_t* entries, int* ids, int* counts, int max);
extern float VestStowZones[4][4];

// From looting.cpp's NearbyHook (the HUD trigger update), right after the gaze re-pick, with the game's gathered list and the gaze
// gather's: collects the lid containers / container items, publishes them for LidHandTick, and returns true when the game's
// current pick (player +5272 / +5280) is a lid container or an item a hand carries - the caller then writes the game's own NULL
// pick (no prompt, X has no target). lid_by_hand=0 -> false at one bool test.
// *promptOut (trace 20261123_1200): the nulled object when it is an UNLOCKED LID container or a PURSE - the HUD prompt is handed
// that object (looting.cpp PickGetHook); nullptr for a carried item, for no null and on every early return.
bool LidHandOnNearby(void* player, void* const* gameData, unsigned gameCount, void* const* gazeData, unsigned gazeCount,
                     void** promptOut);

// Game thread, once per player update (BowDrawTick's top). Grabs, follows, writes, opens, carries, stows. Off = one bool test.
void LidHandTick();

// scePad poll, BEFORE LootPoll (trace 20261119_1240 - a press the lid claims is "owned elsewhere" for loot) and before PushGrabPoll /
// the grip send. leftOwned / rightOwned = a holster / the two-handed hold / the reload took this press (never loot). withholdL1 / withholdR1 come back true while that hand owns a lid / an item, or is next to one with the grip squeezed.
void LidHandPoll(bool vrGrip, bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1);

// WEAPONS DH1 (round 19), pad thread: the door's second chance at a press, after every other owner has polled (regrip.cpp RegripPoll) - a grip closed
// up to 250 ms before the hand reached the handle, or one the limb query held back.
void LidHandDoorPollLate(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1);
// Metres from the empty hand to the handle (or the leaf's edge) of a door that would take its grip; -1 = none. Any thread.
float LidHandDoorReach(int side);
bool LidHandUseTap();                            // SD1, pad thread: press the game's use button (X) now - a grip took a story door
int  LidBackpackUsed();                          // BP1: the weapons the game counts in the backpack, -1 = not read. Game thread
bool LidHandDoorAtHandle(int side);              // ... and it is the HANDLE: no climb hold starts there
bool LidHandDoorPin(int side, float pos[3]);     // game thread: the hand holds a handle - where it is drawn (handpass.cpp HandPassPin)

// The hip yield (trace 20261119_1215, Jay: "We'd have to make it both hip holsters"): true while hand `side` (0 = RIGHT, 1 = LEFT)
// was, at the last game tick, in a published lid's edge zone or an item's zone, or owns a lid / an item. LootYieldAt asks it for both
// hips. lid_by_hand=0 / not ready -> false. COST: one interlocked read.
bool LidHandHandInZone(int side);

// True while hand `side` (0 = RIGHT, 1 = LEFT) carries a lid container's item - from the take to the release (stowed, given back, or
// forgotten). The VR swing's hit is withheld while the right hand carries (trace 20261120_1815, Jay: "a swing can't fire in the hand
// it's being held till it's either dropped or put away"). lid_by_hand=0 -> false. COST: one bool test + one volatile load.
bool LidHandCarrying(int side);

// True when `obj` is a carriable class (ExplodingObject / HeavyObject / HeavyObjectsSpawner) - the HUD prompt hand-off keeps the game's
// own "Take" for it (trace 20261126_1815). lid_by_hand=0 / not ready -> false. COST: three guarded vtable compares.
bool LidHandIsCarriable(void* obj);

// The carried item itself (trace 20261124_1925): hand `side` (0 RIGHT, 1 LEFT)'s item from the take to the release; nullptr when not
// carrying, lid_by_hand=0 or a bad side. Read by boneblend's AFW foreground mask (MaskTick, pad poll) - a pointer only; every read through
// it is fault-guarded there, and it can name a freed object for a poll (the game's take / a destroyed item before lidhand sees it).
// COST: one bool test + one volatile load.
void* LidHandCarriedItem(int side);

// THE VEST's immediate use of a carried loose item (Jay 2026-12-11). Game thread.
//   LidHandCarriedInfo: the carried loose item's ItemID / ItemType (its descriptor) and mesh; false = none, a carriable, or unreadable.
//   LidHandRequestUse:  take it into the inventory on the next LidHandTick (the satchel's take); the entry goes to VestOnCarriedTaken.
//   LidDropEntryAt:     the game's drop (+B9EEF0) of `count` of an inventory entry, moved to the 3x4 world matrix W, falling. `out` names
//                       the outcome. Returns the dropped item, or null (nothing dropped).
bool LidHandCarriedInfo(int side, int* id, int* type, char* mesh, size_t meshCap);
void LidHandRequestUse(int side);
void* LidDropEntryAt(void* player, void* entry, int count, const float* W, char* out, size_t n);
// PHYSICAL TOSS (test vest-21, plan docs/plans/2026-12-12-physical-weights.md Stage 1): the game's drop of `count` of `entry`, moved to
// W, the game's own forward toss zeroed, physics ON, the player ignored for 1 s, and the velocity `vel` (game world, m/s) set and read
// back. `out` names every step. Returns the dropped item, or null.
void* LidTossEntry(void* player, void* entry, int count, const float* W, const float vel[3], char* out, size_t n);
// Stab-and-stick (test vest-23): drop one of entry at W with no physics started (it is attached to a bone next). Game thread.
bool LidObjWorld(void* obj, float out[12]);
bool LidObjWorldBox(void* obj, float out[6]);   // the engine's world box (min xyz, max xyz) - any IControlObject
bool LidObjGetVel(void* obj, float v[3]);
bool LidObjSetVel(void* obj, const float v[3]);
bool LidObjIgnorePlayer(void* obj, float sec);   // it passes the player's body for this long
void* LidStickEntry(void* player, void* entry, const float* W, char* out, size_t n);

// Jay's approved per-item grip (trace 20261120_2057): the carried mesh's row in lid_item_poses.inc for hand `side` (0 RIGHT, 1 LEFT),
// from the take to the release; -1 = not carrying, or the mesh has no row (today's placement and the game's fingers), or lid_by_hand=0.
// Read by boneblend's LidFingersApply on the finger pass. COST: one bool test + one volatile load.
int LidHandPoseRow(int side);
// The row's data for `side`: 17 pins (LidHandPinCount) - local rotation (3x3 row-major), local translation, the skeleton rest rotation,
// the pin names (r_ / l_) - and the mesh name. Pointers into lidhand.cpp's own table (the only TU that includes it). False = bad row.
bool LidHandPoseData(int row, int side, const float (**pin)[9], const float (**pinT)[3], const float (**rest)[9],
                     const char* const** names, const char** mesh);
int LidHandPinCount();
// The armory (armory.cpp, test vest-16): put a DroppedItem at world matrix m (SetWorldXform), zero its drop flight and, with
// physicsOff, turn its physics off so it stays where it is put until a hand takes it. Game thread. 0 = not moved (not READY / a fault),
// 1 = moved but physics left on, 2 = moved and settled.
int LidPlaceWorldItem(void* obj, const float m[12], bool physicsOff);
// Game thread (armory.cpp, test vest-17): take this real world item into the hand on the next LidHandTick, like a grabbed world item
// (a weapon goes through pickup-equip). One shot; dropped if not taken within 400 ms.
void LidHandForceTake(int side, void* item);
// The hand's game-world position (the rig's grip, the one lidhand reaches with). Any thread.
bool LidHandWorldPos(int side, float out[3]);
// Stab pull-out (blend-1.2): is obj a DroppedItem (a weapon thrown / dropped into the world)? Any thread, one guarded read.
bool LidHandIsDroppedItem(void* obj);
// Jay's posed fuse hold (trace 20261209_1950): the dlvr_fuse_hold row's frame for hand `side` in the DRAWN SOCKET frame (W = D x rel,
// 3x4 row-major, translation in column 3). False = no such row, or lid_by_hand off. Read by fusehand at a grab (an event).
bool LidHandFuseHold(int side, float rel[12]);
// WEAPONS UL1: a pose row's item frame (the item in the drawn holder frame, as LidHandFuseHold) by the row's mesh name; false = no such row
bool LidHandRowHold(const char* mesh, int side, float rel[12]);
// STEP 2 W2 (trace 20261211_1530): for a weapon mesh (the drawn model's name - "_hq" is tried off when there is no exact row), the row's
// mirror map T = rel_L x inv(rel_R) (3x4 row-major): a hold in the RIGHT drawn socket frame x T-mapped = Jay's approved LEFT hold in the
// left socket frame. rowOut = the row (-1 = none -> false). Read by boneblend ItemCtlPlace once per item (an event).
bool LidHandWieldMap(const char* mesh, float T[12], int* rowOut);
// The same row's RIGHT hold: the world item's root in the right drawn socket frame (3x4). False = no row. An event (a let-go).
bool LidHandRightRel(const char* mesh, float rel[12]);

// ---- THE GRAVITY GLOVES (trace 20261221_1420; spec docs/superpowers/specs/2026-12-21-gravity-gloves-design.md) - the take and the
// flight are THIS file's (one take path: Jay's grip rows, physics off, the collision category, every let-go). lid_by_hand=0 / not ready
// -> every one refuses. Item kinds are lidhand's (0 Chest, 1 Spawner, 2 Dropped, 3 Carriable).
// HUD thread: obj's item kind by lidhand's own rule (LidHandOnNearby's) and its world box; -1 = not a glove pickup (a container, not an
// item, a carriable - never the gloves', or no box). COST: a few guarded vtable compares + one extents call.
int  LidHandGloveClassify(void* obj, void* player, float box[6]);
// Game thread: may a glove take obj of that kind NOW - not carried by either hand, still that kind, a DroppedItem not flying, a chest item
// only while its container is opened (the in-reach take's item filter). COST: a few guarded reads.
bool LidHandGloveEligible(void* obj, int kind);
// Game thread, from GravGloveTick BEFORE the hands this tick: hand `side` (0 RIGHT, 1 LEFT) takes obj in its take block this tick and
// flies it from where it lies to the hand over flightMs. False = refused now (that hand carries / owns a lid / has a take pending).
bool LidHandGloveTake(int side, void* obj, int kind, double flightMs);
// Game thread: the last glove take's outcome for `side` - 1 taken, -1 refused (*why says why), 0 nothing new. Reading clears it.
int  LidHandGloveResult(int side, const char** why);
// Game thread: obj's engine id and whether it is being destroyed (lidhand's instance check). False = not read / not ready.
bool LidHandObjIdentity(void* obj, int* id, bool* dying);
// The kind's name for logs ("chest", ...).
const char* LidHandKindName(int kind);

}  // namespace dlvr
