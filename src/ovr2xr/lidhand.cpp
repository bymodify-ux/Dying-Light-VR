// lidhand.cpp - see lidhand.h. Spec docs/superpowers/specs/2026-11-18-hand-open-lids-design.md (Jay 2026-11-18: "not affect the
// players view or positioning at all", "physically grab the top of the container and open it/close it", "the item to physically
// appear in the hand until the player stows it", close "Visual only", "Top lids first", option "A"). Trace
// docs/traces/20261118_1711_hand_open_lids.md. Facts (OUR gamedll 97046bba / engine e9fbfc2c): RESEARCH-NATIVE-LOOTING §12-§13.
//
// WHAT IT DOES:
//   - NearbyHook (looting.cpp, HUD trigger update) hands us the game's gathered triggers: ComplexContainers whose mesh + lid bone
//     match lid_hinge_table.inc, and ContainerItems, are published (seqlock); a game pick on one of them is replaced by the game's
//     own NULL pick (the caller's CallSetter) - no prompt, X has no target, so the game's interaction (walk-to, look turn, the
//     player clip - §12) never starts for these containers.
//   - LidHandTick (game thread): a grip edge with the hand in reach of a published lid's box (top half; state 2 or 1 - never 10,
//     locked) owns that lid; its angle follows the hand about the hinge (relative to the grab); SetElementLocalMatrix(lid bone,
//     R(axis, deg) . rest) each tick while it is off rest, the local read back first (an overwrite is counted, logged once).
//     First crossing of lid_open_frac x open in state 2 -> one +B9B930(player, container, info): the game's own open (points,
//     state 1, SpawnItems, its own lid clip). Option A: the hand lets go there and our write for that lid stops until the next grab.
//   - Items: a grip edge in reach of a ContainerItem whose container is open past the open point -> HandCarryTakeAs onto R_HandHolder /
//     L_HandHolder, the grip socket in the palm (trace 20261120_1900) (home = its current parent element = the hook the game attached
//     it to). Grip open in the shoulder zone with the item's
//     action == 1 -> give back, then +B9B930(player, item, info) = the game's own take; anywhere else -> give back. The container
//     leaving state 1 while carried -> forget (the game destroys its placed items, §13.5).
//   - LidHandPoll (scePad poll) withholds L1 / R1 while a hand owns a lid / item or is next to one with the grip squeezed.
// THREADS: LidHandOnNearby on the HUD update (presumed the game thread - looting.cpp's note); LidHandTick on the game thread;
// LidHandPoll on the pad thread. They share a seqlocked list and a few interlocked longs only.
#include "lidhand.h"
#include "fusehand.h"       // FuseHandTick / FuseHandHolding / FuseHandBusy - the fuse panels by hand (trace 20261204_1118)
#include "gloveflight_logic.h"  // gglove::EaseSmooth / BlendRigid34 - upstream's glove flight pose (its take path, LidHandGloveTake)
#include "switchhand.h"     // SwitchHandTick / SwitchHandHolding / SwitchHandBusy - the lever / safe-zone switch by hand (trace 20261209_1435)

#include "boneblend.h"      // RigGripWorldRead (game world grip pose)
#include "camhook.h"        // BoneProbeCapturedModel (the player's FPP body model)
#include "climbing.h"       // ClimbNativeBuildSupported
#include "controllers.h"    // GetControllerSqueeze, GetControllerGripPose
#include "handcarry.h"      // the item on the hand (INV-613 engine attach)
#include "headpose.h"       // GetHeadPose (the shoulder zone)
#include "holster.h"        // HolsterZoneLocal, HolsterCenterX / Y / Z, HolsterRadius - the right-shoulder zone
#include "holster_logic.h"  // holster::kExitScale
#include "costw.h"
#include "lidhand_logic.h"
#include "doorhand_logic.h"   // WEAPONS DH1: doors by the handle
#include "gripclaim_logic.h"  // gripclaim::kDoor
#include "handpass.h"         // GripPlaceGivesWay
#include "door_logic.h"       // D1b: which of a door's words ramp with its swing
#include "looting.h"        // LootReachM (the same reach as loot by hand)
#include "looting_logic.h"  // looting::BoxDist
#include "promptquad.h"     // PromptQuadTick - the in-world prompt, ticked first in LidHandTick (trace 20261123_1356)
#include "throwmarks.h"     // ThrowMarksTick - the Multithrow marks at depth, ticked right after it (trace 20261210_1400)
#include "objmarks.h"       // ObjMarksTick - the quest objective markers at depth, ticked right after that (trace 20261210_1600)
#include "vismarks.h"       // VisMarksTick - the enemy visibility markers at depth, ticked right after those (trace 20261210_1820)
#include "rtti_vtable.h"    // RttiFindVtable
#include "rtticam.h"        // RttiClassNameOf - the door probe names classes (D0)
#include "throwable_logic.h"  // throwable::HandHistory - a carriable's let-go velocity (trace 20261126_1500)
#include "twohand.h"        // RigTwoHandHaptic - the buzz strength (trace 20261118_1905: reuse, no new key)
#include "weaponholster_logic.h"
#include "invkeep.h"   // PackByHand (BP1)
#include "vest.h"           // VestFreeZoneOf / VestOnStowed - a carried item let go at an empty vest slot goes there
#include "uvwrap_logic.h"   // WEAPONS UL1: the UV lamp's grip row
#include "fistswap.h"       // PickupEquip / FistSwapHandEmpty / FistSwapEquip - a grabbed weapon goes straight to the hand
// the grip throw's catch (plan 2026-12-11-weapon-throw-catch Task 7, trace 20261211_1500_weapon_catch)
#include "bodygrab.h"       // BodyGrabHandActive - a hand holding a body does not catch
#include "meleethrow.h"     // WeaponThrowGrip - the feature's switch (nothing is handed over while it is 0)
#include "pushgrab.h"       // PushGrabSessionSolo - the catch is off in co-op (spec §6.7)
#include "weaponcatch.h"    // WeaponCatchPeek / Done / NowMs - the item the grip throw launched
#include "weaponcatch_logic.h"   // wcatch::Tracker - the catch decision (unit-tested)
#include "weaponhold.h"     // WeaponHoldLive - the select's entry may be the hold's detour (trace 20261211_1250)
// F5a, the gun throw (trace docs/traces/20261211_1656_gun_throw.md)
#include "breakout.h"       // BreakoutPlayerGrabbed - no gun throw while a zombie holds the player (as the melee throw)
#include "climbing.h"       // ClimbOwnsArms - no gun throw while climbing owns the arms (trace 20261223_1320, as the melee throw)
#include "calibscreen.h"    // CalibScreenActive - nor on the calibration screen
#include "gunthrow_logic.h" // gthrow::Machine - the gun throw's decision (unit-tested)
#include "overlay.h"        // OverlayVisible - nor with the mod menu up
#include "swing.h"          // MeleeSwingWindowMs - the velocity's minimum span (the swing detector's own)
#include "throwable.h"      // ThrowableBusy, ThrowableGripLetGo - the flight detour hands the thrown gun to the catch

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>   // free - the inventory enumeration's buffer (trace 20261120_2210)
#include <cstring>

#include "../common/log.h"

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

#if __has_include("../common/buildrva.h")
#include "../common/buildrva.h"
#define DLVR_LID_GD_RVA(rva) ::dlvr::buildrva::Gd(rva)
#else
#define DLVR_LID_GD_RVA(rva) (rva)
#endif

namespace dlvr {

// [DEP: lid_by_hand] required-for=opening top-lid containers by hand + items held until stowed (LidByHand) - spec
//      2026-11-18-hand-open-lids-design. tree=INERT at 0: LidHandOnNearby / LidHandTick / LidHandPoll return at their first test,
//      nothing is read or written. Needs vr_grip=1, NOT loot_by_hand (trace 20261119_1240, by code: the shared GetNearbyTriggers
//      detour is installed by the always-on camouflage poll GripCamoPoll -> TryInstall, which has no loot gate, and NearbyHook calls
//      LidHandOnNearby before its loot_by_hand return; LidHandPoll owns its press BEFORE LootPoll). HEADSET: the grip
//      poses + squeeze, the rig's game-world grip (RigGripWorldRead), the player body model (BoneProbeCapturedModel). SHIPS ON
//      from 1.06 (Jay 2026-11-21: "Ship on."; trace 20261121_2237). Shipped OFF in 1.04 / 1.05 (Jay 2026-11-18: "Ship it OFF";
//      trace 20261118_2045): it withheld the game's prompt on every lid
//      container incl. a locked one's lockpick (fixed 2026-11-19, trace 20261119_1135: a locked one keeps the game's prompt), and
//      roomscale pushes the player off the chest. Jay tests it ON on his disk. A carried item has the game's loose-item collision
//      category 2048 from the take to the give-back (trace 20261120_1634: the player's headroom check saw it at the shoulder and the
//      game crouched the player); needs the engine export IControlObject::PhysicsBind, named on the READY line when missing.
//      ALSO the safe-zone fuse panels by hand ride it (fusehand.cpp, trace 20261204_1118, spec 2026-12-04-fuse-panel-by-hand 4.6 -
//      no key of its own): at 0 FuseHandOnNearby / FuseHandTick / FuseHandHolding / FuseHandBusy return at their first test.
//      ALSO the lever / safe-zone switch by hand rides it (switchhand.cpp, trace 20261209_1435, spec 2026-12-09-lever-and-safezone-
//      switch-by-hand 4.8 - no key of its own): at 0 SwitchHandOnNearby / SwitchHandTick / SwitchHandHolding / SwitchHandBusy return
//      at their first test.
//      NEXT LAUNCH ONLY (Jay 2026-12-04: "Option 1, restart for lids"; trace 20261204_1405, spec 2026-12-04-loot-by-hand-untangle 11):
//      the settings row (VR Comfort, "(restart)") reads / writes LidByHandMenu; LidByHand is written ONCE, from it, in
//      LoadLayerConfig (once-guarded) and never again - a menu change can never strand a carried item, an open lid or a fuse.
bool  LidByHand = true;       // the value this session runs with (written once at config load)
bool  LidByHandMenu = true;   // the menu / file value - same compiled default
// [DEP: gun_throw_enable] required-for=the GUN throw (GunThrowEnable, GunThrowTick) - a tester lost guns to accidental throws (Jay
//      2026-12-23, trace 20261223_1300). tree=INERT at 0: the tick sees no gun, so no press arms and DropItem is never called; a gun
//      already in the air is still caught. Off also stops tossing a gun from hand to hand. NEEDS weapon_throw_grip (locked on). The melee
//      throw and the throwables do not read it. HEADSET only.
bool  GunThrowEnable = true;
// [DEP: lid_open_frac] required-for=where the game's own open fires, as a fraction of the lid's open angle (LidOpenFrac). Tier D
//      (my call 0.5, spec §4.4). tree=INERT at lid_by_hand=0. ALSO the lever / safe-zone switch's flip point (switchhand.cpp, trace
//      20261209_1435): the game's TurnOn / TurnOff fires at this fraction of the handle's travel from the end it started at.
float LidOpenFrac = 0.5f;
// L1 (test 5): the game's open at the grab of a closed lid (hidden row lid_open_at_grab). Off = the open at the open point, as before.
bool LidOpenAtGrab = true;
// D0 (test 6): the log-only door probe (hidden row door_probe)
bool DoorProbe = true;
bool DoorPushOpen = true;   // door_push_open (WEAPONS DH1): an open hand, or the held weapon's, that goes into a shut door opens it
bool DoorGripOpen = true;   // door_grip_open (the push, Jay: "door handles if possible"): a grip at a door's handle runs the game's own open / close
bool DiagPickupEquip = false;
bool VestStowProbe = false;
float VestStowZones[4][4] = {
    { -0.12f, -0.30f, -0.20f, 0.07f }, { 0.12f, -0.30f, -0.20f, 0.07f },
    { -0.12f, -0.47f, -0.20f, 0.07f }, { 0.12f, -0.47f, -0.20f, 0.07f }
};

namespace {

namespace lh = lidhand;
#include "lid_hinge_table.inc"   // kLidHinges - tools/lid_hinge_table.py (OUR data, controls in the tool)
constexpr int kRows = static_cast<int>(sizeof(kLidHinges) / sizeof(kLidHinges[0]));
// CLIP-FOLLOW rows (trace 20261121_2145; plan 2026-11-21-clip-follow-containers): the van's rear doors and basket B's lift-off cover -
// not one fixed hinge, so the bone is written at the game's OWN clip frame nearest the hand. Row ids kRows .. kRows + kClipRows - 1; for
// such a row LidState::deg holds the FRAME POSITION t (frames), not degrees. Every shared path reads a row through the accessors below.
#include "lid_clip_table.inc"    // kLidClips / kLidClipFrames - tools/lid_clip_table.py (OUR data, controls in the tool)
bool IsClipRow(int row) { return row >= kRows && row < kRows + kClipRows; }
const LidClipRow& ClipRow(int row) { return kLidClips[row - kRows]; }
const char* RowObject(int row) { return IsClipRow(row) ? ClipRow(row).object : kLidHinges[row].object; }
const float* RowEdge(int row) { return IsClipRow(row) ? ClipRow(row).edge : kLidHinges[row].edge; }
const float* RowPivot(int row) { return IsClipRow(row) ? ClipRow(row).pivot : kLidHinges[row].pivot; }
const float* RowAxis(int row) { return IsClipRow(row) ? ClipRow(row).axis : kLidHinges[row].axis; }
// the open point's base (LidOpenFrac of it fires the game's open): hinge = its open angle; clip = the table frame of the open pose
float RowOpenBase(int row) { return IsClipRow(row) ? static_cast<float>(ClipRow(row).openFrame) : kLidHinges[row].openDeg; }
// the far end of the row's range (the clamp, the ease target): hinge = its open angle; clip = the LAST frame (the game's open jump's pose)
float RowEnd(int row) { return IsClipRow(row) ? static_cast<float>(ClipRow(row).nFrames - 1) : kLidHinges[row].openDeg; }
const float (*ClipFramesOf(int row))[12] { return &kLidClipFrames[ClipRow(row).first]; }
const char* RowUnit(int row) { return IsClipRow(row) ? "frame" : "deg"; }
// Clip rows switched OFF (trace 20261121_2235, Jay RUN CF3: "still a little rough ... disable it just for the basket for now"): skipped
// by LidIdentity, so the object is not a lid to lidhand and the game opens it its own way (prompt + X). The row and its code stay.
// 2026-11-22 (78): the basket is back ON as a FREE LIFT (trace 20261122_1830) - the list is empty (nullptr = no entry).
constexpr const char* kClipRowsOff[] = { nullptr };
bool ClipRowOff(int row)
{
    if (!IsClipRow(row)) { return false; }
    for (const char* o : kClipRowsOff) { if (o && strcmp(ClipRow(row).object, o) == 0) { return true; } }
    return false;
}
// THE FREE LIFT rows (trace 20261122_1830, Jay: basket B "1" -> "Yes"): a clip row with a rim circle (tools/lid_rim_fit.py) is NOT
// clip-followed - the cover rides the hand's drawn holder freely; let go lifted > lh::kFreeLiftOpenM = the game's own open (its leaning
// end pose), else back on closed. Grab zone = the ring. -1 = not a free row.
#include "lid_rim_table.inc"     // kLidRims - tools/lid_rim_fit.py (OUR data, controls in the tool)
int FreeRim(int row)
{
    if (!IsClipRow(row)) { return -1; }
    for (int i = 0; i < kLidRimRows; ++i) { if (strcmp(kLidRims[i].object, ClipRow(row).object) == 0) { return i; } }
    return -1;
}
// The SMOOTHED clip rows (trace 20261121_2225): the basket cover only - rim grab point, stickiness, eased frame. Resolved once by name.
bool ClipSmoothed(int row)
{
    static int s_row = -2;
    if (s_row == -2) {
        s_row = -1;
        for (int i = 0; i < kClipRows; ++i) {
            if (strcmp(kLidClips[i].object, "basket_cover_removing") == 0) { s_row = kRows + i; }
        }
    }
    return row == s_row;
}
// grip-loot containers (trace 20261121_2145, Jay: "just holding grip on the item to loot it should be enough"): the game's open IS the
// loot (containers.loot: "pick_up_money", Trigger_Open) - a grip press with the hand on it calls the game's own execute; no bone moves.
constexpr const char* kGripLootMeshes[] = { "purse_medi_a", "purse_medi_b" };
// Jay's approved per-item grips (trace 20261120_2057): included in THIS TU only - boneblend's finger writer reads rows through
// LidHandPoseData, never a pointer compare (memory const-table-pointers-across-tus).
#include "lid_item_poses.inc"   // kLidPoses - tools/lid_item_poses.py (controls C1-C4 in the tool)
struct LidPoseNames {
    const char* n[kLidPoseCount];
    LidPoseNames() { for (int i = 0; i < kLidPoseCount; ++i) { n[i] = kLidPoses[i].mesh; } }
};
const LidPoseNames kLidPoseNames;
volatile LONG g_poseRow[2] = { -1, -1 };   // tick -> finger pass: the carried item's pose row per side, -1 = none (trace 20261120_2057)

// ---- OUR gamedll 97046bba (RESEARCH §12d / §12e / §13) ----
constexpr uintptr_t kExecuteRva = 0xB9B930;   // sub_180B9B930(player, trigger, info) - the game's execute (§12d)
// sub_180EF4340(obj, key, 0, jump, force) - play the object's interaction-data stage for a key; jump = straight to its END pose
// (ida/lk5_out.txt, lk6_out.txt; trace 20261119_1310). No EGL buildrva row: on EGL the head check below refuses the jump (named).
constexpr uintptr_t kPlayStageRva = 0xEF4340;
constexpr size_t    kStageKeySlotOff = 1416;   // vfunc slot 177 (+EF7220): the stage key for the CURRENT state (6 = Open in state 1)
constexpr float     kOpenEaseS = 0.30f;        // our write carries the lid from the hand to the open angle (my call, a constant)
constexpr size_t    kStateOff = 824;           // PersistentTriggerObjectDI state (ComplexContainer slot 195 +A57BF0 returns it)
constexpr size_t    kItemOwnerOff = 1016;      // ContainerItem -> its ComplexContainer (CreateItem +A6E720 writes it, §12e)
constexpr size_t    kActionSlotOff = 1432;     // vfunc: the trigger's action for a use info (ContainerItem +A69FD0: 1 or 23)
constexpr size_t    kCtlObjOff = 24;           // IControlObject (INV-402)
// IGSObject: ComplexContainer +0x28 (OUR gamedll 97046bba RTTI hierarchy, ida/ccr11_out.txt: GameObject / IGSObject at mdisp 40) - the
// same +40 as PlayerDI (handcarry.cpp kGsoOff). Its record = *(IGSObject+32): record+72 = the level, record+80 = the id (INV-663);
// level+3452 = the level's next id (engine e9fbfc2c AssignNewID +252090 / SetLevel +1347D0). Trace 20261125_1610 v2.
constexpr size_t    kGsoOff = 40;
constexpr size_t    kRecLevelOff = 72, kLevelNextIdOff = 3452;
constexpr int       kStateOpened = 1, kStateClosed = 2, kStateLocked = 10;
constexpr float     kGrip = 0.5f;              // ovr2xr.cpp's vr_grip threshold
// The armory's take (test vest-17, LidHandForceTake): one pending item per hand, taken only within this many ms of the request.
void* volatile      g_forceTake[2] = {};
ULONGLONG           g_forceTakeMs[2] = {};
constexpr ULONGLONG kForceTakeMaxMs = 400;
constexpr int       kMaxPub = 16;
constexpr int       kMaxLids = 8;
constexpr float     kDropDistM = 6.0f;         // a lid this far from the hand stops being written (my call)
// The lid grab zone (trace 20261118_2010, Jay "Yes"): the hand within this of the lid's FAR EDGE (kLidHinges[].edge, a segment that
// rides the lid). Was 0.35 m round the whole box + a top band (trace 20261118_1905) - RUN LH3 grabbed the basket 0.267 m outside its
// box, ~1.0 m from the hinge. My call, a constant (no new key).
constexpr float     kLidEdgeReachM = 0.20f;
// A clip row's frame may move at most this many frames per tick toward the hand (trace 20261121_2145; my call, a constant): keeps the
// basket cover on its own stretch of a turning path and stops a hand that tears away from snapping the door to the far end.
constexpr float     kClipWindowFrames = 6.0f;
// The basket cover's follow (trace 20261121_2225, Jay CF2: "extremely rough"): a far frame must be this much nearer per frame of
// distance to win (a near-tie between two stretches of its looping path no longer flips per tick), and the written frame eases toward
// the chosen one with this time constant. My calls, constants; the van doors (felt fine) keep the plain follow.
constexpr float     kClipStickMPerFrame = 0.003f;
constexpr float     kClipEaseS = 0.05f;

// The use info +B9B930 takes, built as the game builds it (+D2D7A0 / +BC9510; §12e): 40 bytes.
struct UseInfo {
    void*         actor;
    int           slot;          // 0 = primary
    float         f0;            // 0.1
    float         f1;            // 2.6
    unsigned char flags;         // 0
    unsigned char pad[3];
    float         v[4];          // xmmword_181928640 = (1.5708, 1.5708, 1, 1)
};
static_assert(sizeof(UseInfo) == 40, "UseInfo layout (+D2D7A0 / +BC9510 build it on the stack: 8 + 4 + 4 + 4 + 4 + 16)");

struct StrBase { char* p; unsigned size; unsigned cap; };   // ttl::string_base<char> as the game passes it (ptr / size / cap)

using SetLocalFn = void(__fastcall*)(void* model, int elem, const float* m);
using GetLocalFn = const float*(__fastcall*)(void* model, int elem);
using GetIdFn = int(__fastcall*)(void* model, const char* name);
using GetWorldElemFn = const float*(__fastcall*)(void* model, int elem);
using GetParentFn = int(__fastcall*)(void* model, int elem);
using GetMeshNameFn = StrBase*(__fastcall*)(void* model, StrBase* out);
using GetXformFn = const float*(__fastcall*)(void* co);
using GetParentMeshFn = int(__fastcall*)(void* co);
using GetExtentsFn = const float*(__fastcall*)(void* co);
using ExecuteFn = void(__fastcall*)(void* player, void* trigger, UseInfo* info);
using ActionFn = int(__fastcall*)(void* trigger, UseInfo* info);
using PlayStageFn = char(__fastcall*)(void* obj, int key, int a3, char jump, char force);
using StageKeyFn = int(__fastcall*)(void* obj);
// The carried item's collision CATEGORY (trace docs/traces/20261120_1634_carried_item_category.md, design 2026-11-20-carried-item-
// headroom-design; Jay: "the character model crouches" over the shoulder). The player's stand-up check (+CDD890) is a capsule round
// the body that ignores only the player; a carried ContainerItem keeps the engine default category 1 and is seen -> the game's
// auto-crouch. While carried it gets 2048 = what the game gives DroppedItem / QuestLootableItem (+6E3F80 / +DFDF60), outside the
// query mask 0xFFC24307. ENGINE e9fbfc2c CPhysicsBind (vt +831BB8): slot 8 (+64) sets the category (+832, copied onto every geom
// +136), slot 11 (+88) returns it (ida/cd59_eng_out.txt).
// The carried item placed from the DRAWN hand every tick (trace 20261120_2000): the holder element rides the ANIMATION's hand (INV-27 /
// INV-191 - a two-handed rifle's foregrip for the left), so the item's root-level elements are written like ItemCtlPlace writes weapons
// (SetElementWorldMatrix - INV-178: item models are double-buffered, the API never a raw write).
using SetWorldFn = void(__fastcall*)(void* model, int elem, const float* m);
using ElemNumFn  = int(__fastcall*)(void* model);
constexpr int kMaxPlaced = 8;   // root-level elements written per carried item (loot meshes carry one or two)
using PhysicsBindFn = void*(__fastcall*)(void* co);
using BindGetFn = int(__fastcall*)(void* bind);
using BindSetFn = void(__fastcall*)(void* bind, int value);
constexpr size_t kBindSetCategoryOff = 64;   // CPhysicsBind slot 8  (+333E30)
constexpr size_t kBindGetCategoryOff = 88;   // CPhysicsBind slot 11 (+333F80)
constexpr int    kLooseItemCategory = 2048;  // the game's own loose-item category (DroppedItem / QuestLootableItem)

// ---- WORLD ITEMS by hand (plan 2026-11-20-world-items-by-hand, trace 20261120_2210, INV-758, RESEARCH-NATIVE-LOOTING §14) ----
// Physics OFF for a held DroppedItem = the game's own bone attach (+ECF2E0): PhysicsBind slot +256 (type 0, an empty string_base, 1).
// Its OnDetached (+6E94C0) restarts physics by itself at the release.
using BindPhysTypeFn = void*(__fastcall*)(void* bind, int type, StrBase* name, char flag);
constexpr size_t kBindPhysTypeOff = 256;     // CPhysicsBind slot 32 (+334270 -> inner vfunc +1248)
constexpr size_t kDropFlyingOff   = 1376;    // DroppedItem byte: flying to a target point (its CanExecute +6E2430 refuses then)
constexpr size_t kDropSpeedOff    = 1412;    // DroppedItem float: > 0 = the first physics step computes a flight (+6E6D70; INV-577)
// The game's drop of ONE inventory entry: PlayerDI::DropItem (Mac name) +B9EEF0(player, hand, InventoryItem*, bool, const vec3& dir,
// bool, bool removeFromInventory, int count, int group) -> the new DroppedItem (in front of the player, physics on, the plain drop's
// [+1412] = 2.5). Called as +BB9EC0 calls it: (player, -1, entry, 0, zero, 0, 1, count, 0). No EGL buildrva row: the head check refuses.
constexpr uintptr_t kDropItemRva = 0xB9EEF0;
using DropItemFn = void*(__fastcall*)(void* player, int hand, void* entry, unsigned char a4, const float* dir, unsigned char a6,
                                      char remove, int count, int group);
// The player's items, INVKEEP's verified enumeration (invkeep.cpp EnumGroup): [[gamedll +1C16358] + 1920] + 2360 = the container,
// its vfunc +120(container, out vector, category) for the six groups 4 1 8 3 0 9; an item's stack count = the first dword at +64 (INV-755).
constexpr uintptr_t kPlayerGlobalRva = 0x1C16358;
constexpr int kInvCats[6] = { 4, 1, 8, 3, 0, 9 };
constexpr int kMaxInv = 512;
// 24 bytes, as the game's (INV-760, trace 20261121_1614): every enumeration target writes a DWORD at +16 (51) - a 16-byte struct had
// those 4 bytes land on InvSnapshot's saved r15 (RUN CL1's crash). grow / pad are never read.
struct InvVec { void** d; uint32_t n; uint32_t cap; uint32_t grow; uint32_t pad; };
static_assert(sizeof(InvVec) == 24, "the game's inventory out vector is 24 bytes (INV-760)");
using InvEnumFn = void(__fastcall*)(void* cont, InvVec* out, int cat);
using SetXformFn = void(__fastcall*)(void* co, const float* m);   // IControlObject::SetWorldXform
// D1 probe v2 (log only): IModelObject::GetElementNameCStr(int) and GetElementExtentsLocal(int) - the extents (6 floats, min then max)
// come back by value through the hidden pointer in rdx (engine +1424F0: writes [rdx]..[rdx+0x14], returns rdx), the element in r8d
using ElemNameFn = const char*(__fastcall*)(void* model, int elem);
using ElemExtLocalFn = float*(__fastcall*)(void* model, float* out, int elem);

// ---- CARRIED OBJECTS by hand (plan 2026-11-26-carried-objects-by-hand, trace 20261126_1500; facts ENGINE_ARCHITECTURE "WORLD SWITCHES
// + CARRIED OBJECTS", ghidra-project/ida/woc1..woc6, OUR gamedll 97046bba). Gas canisters / crates / bricks: the game's own take (action
// 29) is NEVER called - no ObjectsCarryController, no RT throw, the other hand keeps its weapon (Jay: "Keep its weapon and use it"). ----
// The take actions are lh::IsCarryAction (1 or 29 - RUN CO2: 1 when the object's own CanExecuteTake +1632 passes; woc1 +AA1820 /
// +B33350 / +B35B30)
constexpr size_t kPhysNameVfuncOff  = 528;   // obj vfunc (obj, StrBase* out, type) -> out: the physics script for a type (+B35D80 uses 4)
constexpr int    kPhysTypeDynamic   = 4;     // the spawner's / ResetPhysics' body type
constexpr size_t kSetLinVelVfuncOff = 432;   // ObjectDI slot 54 +EBAD60 SetPhysicsLinearVel(vec3) (throwable.cpp's kSetLinVelVfunc)
constexpr size_t kGetLinVelVfuncOff = 440;   // ObjectDI slot 55 +EBACF0 GetPhysicsLinearVel(out) -> out (zero with no body)
constexpr size_t kSpawnVfuncOff     = 1560;  // HeavyObjectsSpawner slot 195 +B35D80: create + place the HeavyObject it hands out
constexpr size_t kSpawnHasOff = 880, kSpawnObjOff = 888;   // the spawner's handed-out object (smart pointer: +880 set -> +888)
constexpr size_t kCreditHeavyOff = 912, kCreditExplodingOff = 1344;   // the game's throw +D5A8E0 (exact class): the thrower
constexpr size_t kPlayerHandleOff = 88;      // what the game passes with the player (+D5A8E0: player + 88); kGsoOff (40) is above
constexpr uintptr_t kSmartSetRva = 0x8E2D0;  // sub_18008E2D0(field, handle, obj) - the game's smart-pointer set (+D5A8E0 :1989)
constexpr uintptr_t kIgnoreRva = 0xBACA30;   // (player, obj co, seconds): the player ignores the object (+D5A8E0, DropItem +B9EEF0)
constexpr double kCarryVelWindowMs = 60.0;   // the let-go velocity: the fastest >= 30 ms span in the last 60 ms (my call)
constexpr size_t kExplodedFlagOff = 1008;    // ExplodingObject byte: set 1 by its explosion +A9E720 (woc4 :39; +1020 -> 2 / 3 there too)
using NameForTypeFn  = StrBase*(__fastcall*)(void* obj, StrBase* out, int type);
using VecSetFn       = void(__fastcall*)(void* obj, const float* v);
using VecGetFn       = float*(__fastcall*)(void* obj, float* out);
using SpawnFn        = void(__fastcall*)(void* spawner);
using SmartSetFn     = void(__fastcall*)(void* field, void* handle, void* obj);
using IgnoreFn       = void(__fastcall*)(void* player, void* co, float seconds);
using ReplIntervalFn = void(__fastcall*)(void* gso, float a, float b);

SetLocalFn      g_setLocal = nullptr;
GetLocalFn      g_getLocal = nullptr;
GetIdFn         g_getId = nullptr;
GetWorldElemFn  g_getWorldElem = nullptr;
GetParentFn     g_getParent = nullptr;
GetMeshNameFn   g_getMeshName = nullptr;
GetXformFn      g_getXform = nullptr;
GetParentMeshFn g_getParentMesh = nullptr;
GetExtentsFn    g_getExtents = nullptr;
ExecuteFn       g_execute = nullptr;
PlayStageFn     g_playStage = nullptr;   // null = the open jump is off (head check failed) - the open behaves as before
PhysicsBindFn   g_physBind = nullptr;    // null = the carried item keeps its category (named on the READY line); all else as before
SetWorldFn      g_setWorld = nullptr;    // null (or g_elemNum null) = the carried item rides the holder as before (named on READY)
ElemNumFn       g_elemNum = nullptr;
uintptr_t       g_vtContainer = 0, g_vtItem = 0;
// world items (trace 20261120_2210): 0 = that class not found by RTTI (named at READY) - only that kind is not taken by hand
uintptr_t       g_vtDropped = 0, g_vtFlare = 0, g_vtSpawner = 0, g_vtSpawnerR = 0, g_vtSpawnerC = 0;
uintptr_t       g_vtDoor = 0;   // D0: DoorDI (the door probe)
uintptr_t       g_vtMovie = 0;  // SD1: InteractiveMovieTrigger (a door into a scene)
ElemNameFn      g_elemName = nullptr;      // D1 probe v2
ElemExtLocalFn  g_elemExtLocal = nullptr;  // D1 probe v2
DropItemFn      g_dropItem = nullptr;    // null = its head bytes do not match (EGL) - a let-go chest / placed item goes home instead
SetXformFn      g_setXform = nullptr;    // null = the dropped item stays where the game's drop put it (named at READY)
// carried objects (trace 20261126_1500): 0 / null = that class / call not found (named on the CARRIED OBJECTS line) - only it is off
uintptr_t       g_vtExploding = 0, g_vtHeavy = 0, g_vtHeavySpawner = 0;
SmartSetFn      g_smartSet = nullptr;    // null = no throw credit (head bytes differ - EGL has no row)
IgnoreFn        g_ignorePlayer = nullptr;   // null = no 1 s player ignore at the let-go
ReplIntervalFn  g_replInterval = nullptr;   // IGSObject::ReplSetLocalReplicationInterval (engine export)
volatile LONG   g_nThrow = 0;
volatile LONG   g_ready = 0;      // 0 not tried, 1 ready, -1 refused (named once)
void* volatile  g_player = nullptr;   // the PlayerDI NearbyHook was called with (the execute's actor)
// THE INSTANCE CHECK (trace 20261125_1610 v2): the object's own id and its destroying / destroyed flags. Engine exports (dumpbin
// e9fbfc2c): GetID +252080 = *(*(this+32)+80); IsDestroying +252250; IsDestroyed +252280 - the delete +2384D0 sets the first before
// the second, both before the free (INV-663 addendum). Any null = the check is OFF (named at READY), remembered lids trusted as before.
using ObjIdFn = int(__fastcall*)(const void* gso);
using ObjFlagFn = bool(__fastcall*)(const void* gso);
ObjIdFn         g_objId = nullptr;
ObjFlagFn       g_objDying = nullptr, g_objDead = nullptr;
volatile LONG   g_nStaleSlot = 0, g_nStaleId = 0;   // run totals: slots dropped (game thread), cache entries dropped (HUD thread)

// ---- published by LidHandOnNearby (HUD) -> LidHandTick (game) ----
volatile LONG g_pubSeq = 0;
int   g_pubLidN = 0, g_pubItemN = 0;
void* g_pubLid[kMaxPub] = {};
int   g_pubLidRow[kMaxPub] = {};
int   g_pubLidBone[kMaxPub] = {};
float g_pubLidBox[kMaxPub][6] = {};
void* g_pubItem[kMaxPub] = {};
float g_pubItemBox[kMaxPub][6] = {};
int   g_pubItemKind[kMaxPub] = {};   // lh::ItemKind as int (trace 20261120_2210)
int   g_pubLootN = 0;                // grip-loot containers (purses, trace 20261121_2145) - same seqlock
void* g_pubLoot[kMaxPub] = {};
float g_pubLootBox[kMaxPub][6] = {};

// identity cache (HUD thread only): object -> its doors' rows / bones (n = 0: not a lid), checked once per object pointer. A 2-door
// object (wardrobe / cabinet, trace 20261121_1549) = two rows of the same mesh, each its own lid. loot = a grip-loot mesh (a purse).
constexpr int kMaxDoors = 2;
// gid / gidOk (trace 20261125_1610 v2): the object's IGSObject id when the entry was made - a later hit on the same address with another
// live id is a different object built into a freed block, and is identified afresh.
struct IdCache { void* obj; int n; int row[kMaxDoors]; int bone[kMaxDoors]; bool loot; int gid; bool gidOk; };
IdCache g_idc[64] = {};
int     g_idcNext = 0;

// ---- per hand / per lid (game thread), and what the pad thread reads ----
struct LidState {
    void* obj = nullptr; int row = -1; int bone = -1;
    float deg = 0.0f;           // our last written angle (a CLIP row: the frame position t - trace 20261121_2145)
    bool  writing = false;      // write every tick (off rest, owned, or released off rest)
    bool  gameClip = false;     // the game's own clip took it at the open (option A) - no write until the next grab
    bool  overwriteSaid = false;
    // the open (trace 20261119_1310): the game's pose jumped to OPEN, our write eases from the hand's angle to it, then stops
    bool  easing = false;
    float easeFrom = 0.0f;
    LONGLONG easeT0 = 0;        // QPC
    bool  checkHold = false;    // the first tick after the ease: log the game's own pose once
    // a 2-door object's door after that object's game open (trace 20261121_1549, Jay: the other door "Stays shut"): written every tick
    // even at rest, so the game's jumped open pose never shows on a door the hand did not open
    bool  hold = false;
    // the object's IGSObject id this slot belongs to (trace 20261125_1610 v2) - checked against the object itself every tick
    int   gid = -1;
    bool  gidOk = false;
    // L1 evidence (test 6): this grab opened the lid for the game (OPEN AT GRAB); the widest angle the hand took it to since
    bool  grabOpened = false;
    float grabMaxDeg = 0.0f;
};
LidState g_lids[kMaxLids];
struct HandState {
    int   lid = -1;             // index into g_lids while this hand owns a lid
    float lidAtGrab = 0.0f, grabW[3] = {};
    float clipG[3] = {};        // a CLIP row (trace 20261121_2145): the hand's point in the bone's own frame at the grab
    float clipT = 0.0f;         // the basket cover (trace 20261121_2225): the eased frame position written ...
    LONGLONG clipQpc = 0;       // ... and the QPC of its last tick (0 = the first tick after the grab)
    bool  prevDown = false;
    bool  prevZone = false;     // the hand was in a lid's / an item's grab zone last tick (the entry buzz's edge)
    HandCarry carry;            // the item while carried
    void* item = nullptr;
    void* itemOwner = nullptr;
    int   savedCat = 0;         // the item's own collision category, read at the take (restored at the give-back)
    bool  catSet = false;       // we set kLooseItemCategory on the carried item and owe it the restore
    // the drawn-hand placement (trace 20261120_2000): the item's root-level elements and their locals, latched at the take
    int   placeN = 0;
    int   placeElem[kMaxPlaced] = {};
    float placeLocal[kMaxPlaced][12] = {};
    bool  placeSaidFail = false;
    // Jay's approved grip for the carried mesh (trace 20261120_2057): its row, and the item frame in the drawn socket frame (identity =
    // today's placement when the mesh has no row)
    int   poseRow = -1;
    float rel[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    // what is carried (trace 20261120_2210): a chest item (home = its hook), a placed spawner or a dropped item (home = a world matrix)
    lidhand::ItemKind kind = lidhand::ItemKind::Chest;
    bool  physOff = false;      // we switched a DroppedItem's physics off at the take (its OnDetached restarts it)
    throwable::HandHistory hist;   // a carriable's hand positions (game world, QPC ms) from the take - its let-go velocity
    // THE FREE LIFT (trace 20261122_1830): the owned lid rides the drawn holder - the cover's world in the holder's frame at the grab,
    // and the rim centre's world at the row's rest (frame 0) for the let-go rule
    bool  free = false;
    float freeRel[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
    float freeRestC[3] = {};
    bool  freeSaidNoHolder = false;
    // THE GRIP THROW's CATCH (plan 2026-12-11 Task 7, trace 20261211_1500): this carry is a weapon OUR catch took out of the air (its
    // flight stopped by the game's own +6E2730). The right hand's is drawn once the game's take accepts it (R13: not within 0.5 s).
    bool     caught = false;
    LONGLONG caughtQpc = 0;
    bool     promoteSaid = false;  // the "stays carried / draw waiting" line said once per carry
    bool     waitSaid = false;     // fix list F3a (trace 20261211_1420): the "waits for the game's removal" line said once per carry
    float    backdated = -1.0f;    // fix list F3a: the +1304 the stop call stamped (-1 = not back-dated) - for the CAUGHT line
    // THE GRAVITY GLOVES' FLIGHT (trace 20261221_1420): this carry was a glove pull - the root elements' worlds just BEFORE the attach
    // (gloveElem / gloveW0, element order); the placement blends from them to the drawn hand over gloveMs (EaseSmooth), then is today's.
    bool     gloveFly = false;
    LONGLONG gloveQpc0 = 0;
    double   gloveMs = 0.0;
    int      gloveN = 0;
    int      gloveElem[kMaxPlaced] = {};
    float    gloveW0[kMaxPlaced][12] = {};
};
HandState g_hand[2];            // 0 = right, 1 = left (RigGripWorldRead's sides)
volatile LONG g_busy[2] = {};   // tick -> pad: this hand owns a lid / item, or is next to one
volatile LONG g_padOwned[2] = {};   // pad -> tick: an earlier poller owns this press
volatile LONG g_zone[2] = {};       // tick -> pad: this hand is in a lid's edge / an item's zone, or owns one (the hip yield, trace 20261119_1215)
void* volatile g_carried[2] = {};   // tick -> HUD: the items carried (their pick is nulled)
volatile LONG g_useReq[2] = {};      // vest -> tick: take the carried loose item for its use (LidHandRequestUse)
volatile LONG g_nGrab = 0, g_nOpen = 0, g_nTake = 0, g_nStow = 0, g_nGiveBack = 0, g_nForgot = 0, g_nOverwrite = 0, g_nNull = 0;
volatile LONG g_nDrop = 0;   // let-go drops with physics (trace 20261120_2210)
volatile LONG g_nCarryNull = 0;   // carriable picks withheld (X has no target) - trace 20261126_1815

// ---- SEH-guarded game access (no C++ objects in these frames) ----
bool ReadPtr(uintptr_t a, uintptr_t* out)
{
    __try { *out = *reinterpret_cast<const uintptr_t*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool ReadI32(uintptr_t a, int* out)
{
    __try { *out = *reinterpret_cast<const int*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// THE INSTANCE CHECK (trace 20261125_1610 v2): obj's IGSObject id and whether it is being / has been destroyed, read from obj itself
// (it may be a freed block - the same SEH-guarded exposure IsVt already has every tick). False = the check is off or a read faulted.
// COST: three export calls (2-3 reads each).
bool ObjIdentity(void* obj, int* id, bool* dying)
{
    if (!obj || !g_objId || !g_objDying || !g_objDead) { return false; }
    __try {
        const void* g = static_cast<const char*>(obj) + kGsoOff;
        *id = g_objId(g);
        *dying = g_objDying(g) || g_objDead(g);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The level and its next id through a PLAYER's IGSObject record (player+40 -> +32 record, +72 level, level+3452). False = not read.
// COST: three guarded reads.
bool LevelStamp(void* player, uintptr_t* level, int* next)
{
    uintptr_t rec = 0, lv = 0;
    int n = 0;
    if (!player || !ReadPtr(reinterpret_cast<uintptr_t>(player) + kGsoOff + 32, &rec) || !rec || !ReadPtr(rec + kRecLevelOff, &lv) ||
        !lv || !ReadI32(lv + kLevelNextIdOff, &n)) {
        return false;
    }
    *level = lv;
    *next = n;
    return true;
}
bool SafeBox(void* obj, float out[6])
{
    __try {
        const float* e = g_getExtents(static_cast<char*>(obj) + kCtlObjOff);
        if (!e) { return false; }
        for (int k = 0; k < 6; ++k) { out[k] = e[k]; }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeMeshName(void* obj, char* out, size_t n)
{
    // The returned string is NOT freed (the engine's heap is not ours to free into); called once per object (the identity cache).
    __try {
        StrBase s{};
        g_getMeshName(obj, &s);
        if (!s.p) { return false; }
        strncpy_s(out, n, s.p, _TRUNCATE);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeElemId(void* obj, const char* name, int* out)
{
    __try { *out = g_getId(obj, name); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeLocal(void* obj, int elem, float out[12])
{
    __try {
        const float* m = g_getLocal(obj, elem);
        if (!m) { return false; }
        memcpy(out, m, 12 * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetLocal(void* obj, int elem, const float m[12])
{
    __try { g_setLocal(obj, elem, m); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The lid bone's PARENT frame in world: its parent element's world, or the object's world xform when it is a root-level element.
bool SafeParentWorld(void* obj, int elem, float out[12])
{
    __try {
        const int p = g_getParent(obj, elem);
        const float* m = p >= 0 ? g_getWorldElem(obj, p) : g_getXform(static_cast<char*>(obj) + kCtlObjOff);
        if (!m) { return false; }
        memcpy(out, m, 12 * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// An element's own world (the gravity gloves' flight start, trace 20261221_1420) - the same reader SafeParentWorld uses.
bool SafeElemWorld(void* obj, int elem, float out[12])
{
    if (!g_getWorldElem || !obj) { return false; }
    __try {
        const float* m = g_getWorldElem(obj, elem);
        if (!m) { return false; }
        memcpy(out, m, 12 * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeParentMeshElem(void* obj, int* out)
{
    __try { *out = g_getParentMesh(static_cast<char*>(obj) + kCtlObjOff); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeExecute(void* player, void* trig)
{
    UseInfo info{};
    info.actor = player;
    info.slot = 0;
    info.f0 = 0.1f;
    info.f1 = 2.6f;
    info.flags = 0;
    info.v[0] = 1.5707964f; info.v[1] = 1.5707964f; info.v[2] = 1.0f; info.v[3] = 1.0f;
    __try { g_execute(player, trig, &info); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The open jump (trace 20261119_1310): the key the state setter itself uses (vfunc +1416), then +EF4340 with jump + force -> the
// container's own Open stage at its END pose. *key = -1 when the read faulted.
bool SafeOpenJump(void* obj, int* key)
{
    *key = -1;
    if (!g_playStage) { return false; }
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(obj);
        const StageKeyFn kf = *reinterpret_cast<const StageKeyFn*>(vt + kStageKeySlotOff);
        *key = kf(obj);
        if (*key <= 0) { return false; }
        g_playStage(obj, *key, 0, 1, 1);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeElemNum(void* obj, int* out)
{
    if (!g_elemNum || !obj) { return false; }
    __try { *out = g_elemNum(obj); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeElemParent(void* obj, int elem, int* out)
{
    __try { *out = g_getParent(obj, elem); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetWorld(void* obj, int elem, const float m[12])
{
    if (!g_setWorld || !obj) { return false; }
    __try { g_setWorld(obj, elem, m); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// a 3x4 (rows; translation in [3] [7] [11]) times a 3x4: out = a . b
void Mul34(const float a[12], const float b[12], float out[12])
{
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c) {
            float v = a[4 * r + 0] * b[c] + a[4 * r + 1] * b[4 + c] + a[4 * r + 2] * b[8 + c];
            if (c == 3) { v += a[4 * r + 3]; }
            out[4 * r + c] = v;
        }
    }
}

// The carried item's collision category through its IPhysicsBind (see kLooseItemCategory). SEH-guarded; false = not read / not set.
bool SafeGetCategory(void* obj, int* out)
{
    if (!g_physBind || !obj) { return false; }
    __try {
        void* bind = g_physBind(static_cast<char*>(obj) + kCtlObjOff);
        if (!bind) { return false; }
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(bind);
        *out = (*reinterpret_cast<const BindGetFn*>(vt + kBindGetCategoryOff))(bind);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetCategory(void* obj, int cat)
{
    if (!g_physBind || !obj) { return false; }
    __try {
        void* bind = g_physBind(static_cast<char*>(obj) + kCtlObjOff);
        if (!bind) { return false; }
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(bind);
        (*reinterpret_cast<const BindSetFn*>(vt + kBindSetCategoryOff))(bind, cat);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeAction(void* trig, void* player, int* out)
{
    UseInfo info{};
    info.actor = player;
    info.f0 = 0.1f;
    info.f1 = 2.6f;
    info.v[0] = 1.5707964f; info.v[1] = 1.5707964f; info.v[2] = 1.0f; info.v[3] = 1.0f;
    __try {
        uintptr_t vt = 0, fn = 0;
        if (!ReadPtr(reinterpret_cast<uintptr_t>(trig), &vt) || !ReadPtr(vt + kActionSlotOff, &fn) || !fn) { return false; }
        *out = reinterpret_cast<ActionFn>(fn)(trig, &info);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The trigger's own CanExecute(action, &info) (vfunc +1048, RESEARCH-NATIVE-LOOTING §12d; ExplodingObject +AA1950 / HeavyObject +B33470 /
// HeavyObjectsSpawner +B35C10 - woc1): enabled, active on module, a pile with none out, the player able (final review findings 1 / 2).
using CanExecFn = bool(__fastcall*)(void* trigger, int action, UseInfo* info);
constexpr size_t kCanExecSlotOff = 1048;
bool SafeCanExecute(void* trig, void* player, int action, bool* out)
{
    UseInfo info{};
    info.actor = player;
    info.f0 = 0.1f;
    info.f1 = 2.6f;
    info.v[0] = 1.5707964f; info.v[1] = 1.5707964f; info.v[2] = 1.0f; info.v[3] = 1.0f;
    __try {
        uintptr_t vt = 0, fn = 0;
        if (!ReadPtr(reinterpret_cast<uintptr_t>(trig), &vt) || !ReadPtr(vt + kCanExecSlotOff, &fn) || !fn) { return false; }
        *out = reinterpret_cast<CanExecFn>(fn)(trig, action, &info);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// ---- THE GRIP THROW's CATCH (plan 2026-12-11-weapon-throw-catch Task 7, trace 20261211_1500_weapon_catch) ----
// The stop call (R13, Task 1 ruling): DroppedItem vfunc +1568 = +6E2730(item, actor, float, bool) - the game's own plain-drop
// bookkeeping (+1376 = 0, +1412 = 0, +1304 = now, thrower = the actor). Called only when the item's slot IS gd + that rva.
constexpr size_t    kDropByActorSlot = 1568;
constexpr uintptr_t kDropByActorRva  = 0x6E2730;
using DropByActorFn = void(__fastcall*)(void* item, void* actor, float f, bool b);
uintptr_t g_dropByActor = 0;   // Ready(): gd + the rva (0 = not resolved: no catch, named)
// The game's quick-slot select +BD6F60(player, slot, flag) -> char (INV-573; corpus 00BD6F60 :42-104: rows [[player+10648] + 24*slot],
// hand 0 item at +0, hand 1 at +8, the row count dword [player+10656]). Entry bytes: the set-aside gamedll 97046bba, read 2026-12-11.
constexpr uintptr_t kSelectSlotRva = 0xBD6F60;
constexpr unsigned char kSelectSlotHead[15] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18 };
using SelectSlotFn = char(__fastcall*)(void* player, unsigned slot, char flag);
SelectSlotFn g_selectSlot = nullptr;   // Ready(): null = a caught weapon is taken into the inventory but not selected (named)
constexpr size_t   kQsRowsOff = 10648, kQsCountOff = 10656, kQsStride = 24;
constexpr unsigned kQsMaxRows = 32;
constexpr size_t   kHand0SelOff = 5808;   // the hand-0 selected reference (+0 handle, +8 item) - fistswap.cpp kSelectedOff
constexpr int      kFistsType = 10;       // the fists' ItemType (INV-563 control) - fistswap.cpp kFistsType
// Fix list F3a (trace 20261211_1420): the take's CanExecute +6E2430 :41-42 refuses within 0.5 s of the item's +1304 (float game time),
// which the stop call stamps = now. Right after the stop it is written back by 0.6 s (> 0.5): the take then waits only for the game's
// removal of the thrown weapon (WeaponHoldArmed), not 600 ms. +1304's only reader in OUR gamedll is CanExecute (R15 closure); its :22
// 30 s branch is short-circuited because the thrower (the stop call writes = player) is the taker.
constexpr size_t   kDropTakeTimeOff = 1304;
constexpr float    kTakeBackdateSec = 0.6f;
// Fix list F1 (trace 20261211_1420): the player ignore over the whole catchable flight - +BACA30(player, item+24, 3.0) at TRACKED (= the
// tracker's backstop) - and its removal with the game's own +BACC10(player, &next, item+24) (erase + NativeModifyInteraction(key, 0), the
// call the player update's expiry walk makes, +B9F600 :220; a missing key writes *next = 0 and calls nothing). Entry: the set-aside
// gamedll 97046bba.
constexpr float     kCatchIgnoreSec = static_cast<float>(dlvr::wcatch::kMaxTrackMs / 1000.0);
constexpr uintptr_t kUnignoreRva = 0xBACC10;
constexpr unsigned char kUnignoreHead[16] = { 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x20 };
using UnignoreFn = void**(__fastcall*)(void* player, void** next, void* key);
UnignoreFn g_unignore = nullptr;   // Ready(): null = OFF (named) - the game's own expiry ends the entry after 3 s
// Fix list F3b (trace 20261211_1420): PlayerDI::UpdateItem(EHand, bool immediate) (Mac name) = ours +BAEEC0(player, hand, immediate):
// the CURRENT item set from the selected one now, not after its 0.2 s count-down (R15). `this` = the select's player (+BD23B0 :187-189).
constexpr uintptr_t kUpdateItemRva = 0xBAEEC0;
constexpr unsigned char kUpdateItemHead[16] = { 0x48, 0x8B, 0xC4, 0x44, 0x88, 0x40, 0x18, 0x89, 0x50, 0x10, 0x48, 0x89, 0x48, 0x08, 0x55, 0x57 };
using UpdateItemFn = void(__fastcall*)(void* player, unsigned hand, char immediate);
UpdateItemFn g_updateItem = nullptr;   // Ready(): null = OFF (named) - the game's own 0.2 s count-down then draws it
// The catch decision's state (game thread only).
dlvr::wcatch::Tracker g_catch;
unsigned g_catchGen = 0;           // the hand-off the tracker follows (0 = none)
int      g_catchId = -1;           // its IGSObject id, latched when first seen
bool     g_catchIdOk = false;
bool     g_catchIgn = false;       // fix list F1 (trace 20261211_1420): the tracked item's 3 s player ignore is set (removed at its end)
void*    g_catchIgnObj = nullptr;  // ... on this item
void*    g_catchTake[2] = {};      // this tick's caught item per hand (0 right, 1 left) - the per-hand take block takes it
// THE GRAVITY GLOVES' TAKE (trace 20261221_1420): GravGloveTick (game thread, before the hands) names one item per hand; the per-hand take
// block takes it this tick (as the catch, without the catch's stop / back-date and without a grip edge). Result read by LidHandGloveResult.
void*       g_gloveTake[2] = {};
int         g_gloveKind[2] = {};
double      g_gloveFlightMs[2] = {};
int         g_gloveResult[2] = {};   // 0 none, 1 taken, -1 refused
const char* g_gloveWhy[2] = {};
float    g_catchDist[2] = {};
volatile LONG g_nCatch = 0, g_nCatchEnd = 0, g_nDrawn = 0;

// ---- F5a: THE GUN THROW (design docs/superpowers/specs/2026-12-11-firearm-throw-catch-design.md §2 F5a, trace
// docs/traces/20261211_1656_gun_throw.md). The game has no firearm throw: ours is its DropItem with an aim point (R9's shape), the hold
// armed first (the removal runs INSIDE DropItem, G1), the flight watched (G5); the catch is the melee one; the loaded rounds are put back
// on the caught gun with the game's own setter (F5 READ 2: the clip is a view into the pouch total, so the drop lost none). Entry bytes:
// the installed gamedll md5 97046bba, read 2026-12-11 (scratchpad f5hex.py; control: the same read gives DropHeadOk's +B9EEF0 bytes and
// reload.cpp's kAmmoIdHead / kSpareHead exactly). Any mismatch -> the gun throw is OFF, named at READY.
constexpr uintptr_t kGunSetCountRva = 0x6F2EC0;   // ItemInfo::SetCount (Mac name)(ItemInfo* = item + 64, int): clamps a firearm to its clip
constexpr unsigned char kGunSetCountHead[22] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20,
                                                 0x48, 0x8B, 0x41, 0x18, 0x48, 0x8B, 0xF1 };
constexpr uintptr_t kGunAmmoIdRva = 0x6F2F50;     // const int*(ItemInfo*) - its ammo ItemID (reload.cpp kAmmoIdRva)
constexpr unsigned char kGunAmmoIdHead[21] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x41, 0x18, 0x48,
                                               0x8B, 0xF9, 0x48, 0x83, 0xC1, 0x18 };
constexpr uintptr_t kGunPouchRva = 0xBD0270;      // int(player, const int* ammoId, char sub): the pouch count; sub 1 minus the clip
constexpr unsigned char kGunPouchHead[22] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20,
                                              0x48, 0x8B, 0x81, 0x38, 0x09, 0x00, 0x00 };
using GunSetCountFn = unsigned long long(__fastcall*)(void* info, int count);
using GunAmmoIdFn = const int*(__fastcall*)(void* info);
using GunPouchFn = int(__fastcall*)(void* player, const int* ammoId, char sub);
GunSetCountFn g_gunSetCount = nullptr;   // Ready(): null = OFF (named)
GunAmmoIdFn   g_gunAmmoId = nullptr;
GunPouchFn    g_gunPouch = nullptr;
bool          g_gunOk = false;           // Ready(): DropItem and the three above all resolved
constexpr unsigned long long kFirearmMask = 0x2501FC0000ULL;   // types 18-24, 32, 34, 37 - the game's own firearm test (+6F2EC0, +DB02F0)
constexpr int    kCrossbowType = 37;     // OUT (Jay: bows / crossbows "require alot of work"); INV-676 "group 5 (Crossbow)"
constexpr size_t kItemCountOff = 64;     // ItemInfo at item + 64; its first int = a firearm's loaded count (R15b)
constexpr float  kGunAimM = 20.0f;       // the aim point: the hand's world position + this along its world velocity (my value)
constexpr double kGunRecMs = 15000.0;    // a throw's record is dropped this long after it (no catch - its rounds stay spare)
constexpr int    kGunWorldRing = 32;
// Game thread only.
dlvr::gthrow::Machine g_gun;
struct GunWorld { double t[kGunWorldRing]; float p[kGunWorldRing][3]; int head; int n; };
GunWorld g_gunW = {};                    // the right grip's GAME-WORLD positions while armed (the aim direction)
struct GunRec { void* obj; int saved; int type; double tMs; long n; };
GunRec   g_gunRec = {};                  // the last thrown gun's DroppedItem + its saved loaded count (obj null = none)
long     g_nGunThrow = 0, g_nGunRefused = 0;

bool SelectSlotHeadOk(const unsigned char* p)
{
    __try {
        for (int i = 0; i < 15; ++i) {
            if (p[i] != kSelectSlotHead[i]) { return false; }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// 1 = called; 0 = the item's vfunc +1568 is not +6E2730 (or not resolved); -1 = a fault.
int SafeStopFlight(void* item, void* actor)
{
    if (!g_dropByActor || !item) { return 0; }
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(item);
        const uintptr_t fn = *reinterpret_cast<const uintptr_t*>(vt + kDropByActorSlot);
        if (fn != g_dropByActor) { return 0; }
        reinterpret_cast<DropByActorFn>(fn)(item, actor, 0.0f, false);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// Hand 0's selected item type: -2 = none selected, -1 = a fault, else the ItemType (10 = the fists).
int SafeHand0Type(void* player)
{
    if (!player) { return -1; }
    __try {
        const uintptr_t at = reinterpret_cast<uintptr_t>(player) + kHand0SelOff;
        const uintptr_t ref = *reinterpret_cast<const uintptr_t*>(at);
        const uintptr_t item = ref ? *reinterpret_cast<const uintptr_t*>(at + 8) : 0;
        if (!item) { return -2; }
        const uintptr_t desc = item + 88;
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(desc);
        const uintptr_t fn = *reinterpret_cast<const uintptr_t*>(vt + 448);
        if (!fn) { return -1; }
        return reinterpret_cast<int(__fastcall*)(uintptr_t)>(fn)(desc);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// The quick-slot row whose hand-0 item is `invItem`: the slot, -1 = in no row, -2 = the rows did not read (or over kQsMaxRows).
int SafeFindSlot(void* player, void* invItem, unsigned* rows)
{
    *rows = 0;
    if (!player || !invItem) { return -2; }
    __try {
        const uintptr_t p = reinterpret_cast<uintptr_t>(player);
        const unsigned n = *reinterpret_cast<const unsigned*>(p + kQsCountOff);
        *rows = n;
        const uintptr_t base = *reinterpret_cast<const uintptr_t*>(p + kQsRowsOff);
        if (!base || n > kQsMaxRows) { return -2; }
        for (unsigned s = 0; s < n; ++s) {
            if (*reinterpret_cast<const uintptr_t*>(base + kQsStride * s) == reinterpret_cast<uintptr_t>(invItem)) {
                return static_cast<int>(s);
            }
        }
        return -1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -2; }
}
// 1 / 0 = the game's own return; -1 = not resolved (its code did not match); -2 = a fault.
int SafeSelectSlot(void* player, int slot)
{
    if (!g_selectSlot) { return -1; }
    __try { return g_selectSlot(player, static_cast<unsigned>(slot), 0) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -2; }
}
// Fix list F1 / F3b head checks: the first n bytes are exactly `want`.
bool HeadIs(const void* p, const unsigned char* want, int n)
{
    __try {
        const unsigned char* b = static_cast<const unsigned char*>(p);
        for (int i = 0; i < n; ++i) {
            if (b[i] != want[i]) { return false; }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Fix list F3b: 1 = called; 0 = OFF (its code did not match); -1 = a fault.
int SafeUpdateItemNow(void* player)
{
    if (!g_updateItem) { return 0; }
    __try { g_updateItem(player, 0, 1); return 1; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// Fix list F3a: the item's +1304 written back by `sec`. False = a fault. *was = the value before.
bool SafeBackdateTake(void* item, float sec, float* was)
{
    __try {
        float* p = reinterpret_cast<float*>(static_cast<char*>(item) + kDropTakeTimeOff);
        *was = *p;
        *p = *was - sec;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Fix list F1: 1 = removed (the game's call made), 0 = OFF (its code did not match), -1 = a fault.
int SafeUnignore(void* player, void* obj)
{
    if (!g_unignore) { return 0; }
    if (!player || !obj) { return -1; }
    __try {
        void* next = nullptr;
        g_unignore(player, &next, static_cast<char*>(obj) + kCtlObjOff);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// ---- world items (trace 20261120_2210) ----
// Physics OFF on a held DroppedItem: PhysicsBind slot +256 (type 0, empty name, 1) - the game's own +ECF2E0 call before its bone attach.
bool SafePhysicsOff(void* obj)
{
    if (!g_physBind || !obj) { return false; }
    __try {
        void* bind = g_physBind(static_cast<char*>(obj) + kCtlObjOff);
        if (!bind) { return false; }
        StrBase none{};
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(bind);
        (*reinterpret_cast<const BindPhysTypeFn*>(vt + kBindPhysTypeOff))(bind, 0, &none, 1);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeReadByte(uintptr_t a, unsigned char* out)
{
    __try { *out = *reinterpret_cast<const volatile unsigned char*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// [obj+1412] = 0.0f: the first physics step then computes no flight (target zero, not `again`) - the item falls (RESEARCH §14 (6b)).
bool SafeZeroDropSpeed(void* obj, float* was)
{
    __try {
        float* p = reinterpret_cast<float*>(static_cast<char*>(obj) + kDropSpeedOff);
        *was = *p;
        *p = 0.0f;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetXform(void* obj, const float m[12])
{
    if (!g_setXform || !obj) { return false; }
    __try { g_setXform(static_cast<char*>(obj) + kCtlObjOff, m); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeGetXform(void* obj, float out[12])
{
    if (!g_getXform || !obj) { return false; }
    __try {
        const float* m = g_getXform(static_cast<char*>(obj) + kCtlObjOff);
        if (!m) { return false; }
        memcpy(out, m, 12 * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// ---- carried objects (trace 20261126_1500) ----
bool IsVt(void* obj, uintptr_t vt);   // below
// Physics ON at the let-go, the spawner's own idiom (+B35D80): the object's physics script for type 4 (vfunc +528 into a string_base the
// game allocates - freed with the same CRT free as the inventory buffer), then PhysicsBind slot +256 (4, name, 1). These classes' detach
// restarts nothing (their OnDetached = the engine base, +114B0 = ret - woc5 / woc6), so this is the only restart.
bool SafePhysicsOn(void* obj)
{
    if (!g_physBind || !obj) { return false; }
    StrBase name{};
    bool ok = false;
    __try {
        const uintptr_t ovt = *reinterpret_cast<const uintptr_t*>(obj);
        StrBase* nm = (*reinterpret_cast<const NameForTypeFn*>(ovt + kPhysNameVfuncOff))(obj, &name, kPhysTypeDynamic);
        void* bind = g_physBind(static_cast<char*>(obj) + kCtlObjOff);
        if (bind && nm) {
            const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(bind);
            (*reinterpret_cast<const BindPhysTypeFn*>(vt + kBindPhysTypeOff))(bind, kPhysTypeDynamic, nm, 1);
            ok = true;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    free(name.p);
    return ok;
}
// The game's throw credit (+D5A8E0): by EXACT class, as the game tests it - HeavyObject +912, ExplodingObject +1344 (a derived
// GasTankObject / QuestExplodingObject is not credited by the game either) = the player, then its replication interval (100, 300).
// *field = the offset written (0 = not one of the two exact classes).
// The outcome by its real reason (review minor 6, trace 20261126_1800): no export / not one of the two exact classes / a fault.
lh::CreditResult SafeCredit(void* obj, void* player, int* field)
{
    *field = 0;
    if (!g_smartSet) { return lh::CreditResult::NoExport; }
    if (!obj || !player) { return lh::CreditResult::NotCalled; }
    const size_t off = IsVt(obj, g_vtHeavy) ? kCreditHeavyOff : IsVt(obj, g_vtExploding) ? kCreditExplodingOff : 0;
    if (!off) { return lh::CreditResult::NotExactClass; }
    __try {
        g_smartSet(static_cast<char*>(obj) + off, static_cast<char*>(player) + kPlayerHandleOff, player);
        if (g_replInterval) { g_replInterval(static_cast<char*>(obj) + kGsoOff, 100.0f, 300.0f); }
        *field = static_cast<int>(off);
        return lh::CreditResult::Given;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return lh::CreditResult::Faulted; }
}
bool SafeIgnorePlayer(void* player, void* obj)
{
    if (!g_ignorePlayer || !player || !obj) { return false; }
    __try { g_ignorePlayer(player, static_cast<char*>(obj) + kCtlObjOff, 1.0f); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Fix list F1: the same call for `sec` seconds (a second call on the same key only rewrites its expiry - +BACA30 :58).
bool SafeIgnoreFor(void* player, void* obj, float sec)
{
    if (!g_ignorePlayer || !player || !obj) { return false; }
    __try { g_ignorePlayer(player, static_cast<char*>(obj) + kCtlObjOff, sec); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeSetLinVel(void* obj, const float v[3])
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(obj);
        (*reinterpret_cast<const VecSetFn*>(vt + kSetLinVelVfuncOff))(obj, v);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool SafeGetLinVel(void* obj, float out[3])
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(obj);
        float tmp[4] = {};
        const float* p = (*reinterpret_cast<const VecGetFn*>(vt + kGetLinVelVfuncOff))(obj, tmp);
        if (!p) { return false; }
        out[0] = p[0]; out[1] = p[1]; out[2] = p[2];
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// A pile (HeavyObjectsSpawner): its own spawn (vfunc +1560 = +B35D80, the call its execute makes) once, then the object it handed out.
// nullptr = refused (one already out: +880 && +888 before the call; nothing at +888 after it; a fault).
void* SafeSpawnFrom(void* spawner)
{
    __try {
        uintptr_t has = 0, cur = 0;
        if (!ReadPtr(reinterpret_cast<uintptr_t>(spawner) + kSpawnHasOff, &has) ||
            !ReadPtr(reinterpret_cast<uintptr_t>(spawner) + kSpawnObjOff, &cur)) { return nullptr; }
        if (has && cur) { return nullptr; }
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(spawner);
        (*reinterpret_cast<const SpawnFn*>(vt + kSpawnVfuncOff))(spawner);
        if (!ReadPtr(reinterpret_cast<uintptr_t>(spawner) + kSpawnHasOff, &has) || !has ||
            !ReadPtr(reinterpret_cast<uintptr_t>(spawner) + kSpawnObjOff, &cur) || !cur) { return nullptr; }
        return reinterpret_cast<void*>(cur);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
// +8E2D0's first 16 bytes (set-aside gamedll 97046bba, read 2026-11-26 heads.py; control: the same read of +B9B930 == ExecHeadOk):
// mov [rsp+8],rbx / mov r9,[rcx] / xor ebx,ebx / mov r11,r8 / test r9,r9. Mismatch = no credit, named.
bool SmartSetHeadOk(const unsigned char* p)
{
    static const unsigned char kHead[16] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x4C, 0x8B, 0x09, 0x33, 0xDB, 0x4D, 0x8B, 0xD8, 0x4D, 0x85, 0xC9 };
    __try {
        for (int i = 0; i < 16; ++i) { if (p[i] != kHead[i]) { return false; } }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// +BACA30's first 16 bytes (same read): test rdx,rdx / jz rel32 / push rdi / push r14 / sub rsp,48h - the rel32 (5-8) not compared.
bool IgnoreHeadOk(const unsigned char* p)
{
    static const unsigned char kHead[16] = { 0x48, 0x85, 0xD2, 0x0F, 0x84, 0x8C, 0x01, 0x00, 0x00, 0x57, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x48 };
    __try {
        for (int i = 0; i < 16; ++i) {
            if (i >= 5 && i <= 8) { continue; }
            if (p[i] != kHead[i]) { return false; }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// A gas canister / crate / pile the game would carry RIGHT NOW (trace 20261126_1500): one of the three exact classes, the game's own
// action test (+1432) answers a take action (1 or 29, RUN CO2), AND its own CanExecute(that action) agrees (final review findings 1 / 2: the action test does NOT see a pile
// with its object out, a disabled object or one inactive on its module - CanExecute does, woc1 +B35C10 / +AA1950 / +B33470).
// HUD thread (NearbyHook); two vfunc calls per candidate of these classes per gather.
bool CarriableNow(void* obj, void* player)
{
    if (!(IsVt(obj, g_vtExploding) || IsVt(obj, g_vtHeavy) || IsVt(obj, g_vtHeavySpawner)) || !player) { return false; }
    int action = -1;
    bool can = false;
    const bool actOk = SafeAction(obj, player, &action);
    // RUN CO2: the take action is 1 (CanExecuteTake passed) or 29 - CanExecute is asked with the action the game returned
    const bool canOk = actOk && lh::IsCarryAction(action) && SafeCanExecute(obj, player, action, &can);
    const bool yes = canOk && lh::CarriableGrabbable(action, can);
    // RUN CO1 diagnostic (Jay: "Yes, go ahead" - grip did not take a canister that showed the game's X prompt): the first 12 candidates
    // of the three classes with every test's value - so a refusal names itself. COST: one interlocked increment per candidate after 12.
    static LONG s_n = 0;
    const LONG n = InterlockedIncrement(&s_n);
    if (n <= 12) {
        char mesh[96] = "(name not read)";
        if (g_getMeshName) { SafeMeshName(obj, mesh, sizeof(mesh)); }
        // [PROBE: CARRYHAND] gate=lid_by_hand  site=FLAT  log-only=yes
        LOG("lidhand: [CARRYHAND] CANDIDATE %ld of 12: %s %p mesh '%s' | action %s %d (want 1 or 29) | CanExecute(that action) %s | -> %s", n,
            IsVt(obj, g_vtExploding) ? "ExplodingObject" : IsVt(obj, g_vtHeavy) ? "HeavyObject" : "HeavyObjectsSpawner", obj, mesh,
            actOk ? "read" : "*** NOT READ (fault / no vtable slot) ***", action,
            !canOk ? (actOk && lh::IsCarryAction(action) ? "*** NOT READ ***" : "not asked (not a take action)") : (can ? "true" : "FALSE"),
            yes ? "PUBLISHED (grabbable)" : "*** NOT published ***");
    }
    return yes;
}
// THE ITEM KINDS (trace 20261120_2210, INV-758) - one rule for LidHandOnNearby and the gravity gloves (trace 20261221_1420): a chest item,
// a DroppedItem / Flare, a placed spawner (it IS the item), a carriable the game would let the player take NOW; -1 = none of them. A
// container is tested by the caller first. player == nullptr never asks the carriable test (CarriableNow refuses without a player).
int ItemKindOf(void* obj, void* player)
{
    return IsVt(obj, g_vtItem) ? static_cast<int>(lh::ItemKind::Chest)
         : (IsVt(obj, g_vtDropped) || IsVt(obj, g_vtFlare)) ? static_cast<int>(lh::ItemKind::Dropped)
         : (IsVt(obj, g_vtSpawner) || IsVt(obj, g_vtSpawnerR) || IsVt(obj, g_vtSpawnerC)) ? static_cast<int>(lh::ItemKind::Spawner)
         : CarriableNow(obj, player) ? static_cast<int>(lh::ItemKind::Carriable)
         : -1;
}
// QPC ticks -> ms (the rig's grip read carries its QPC)
double QpcMs(long long qpc)
{
    static LARGE_INTEGER s_f = {};
    if (!s_f.QuadPart) { QueryPerformanceFrequency(&s_f); }
    return s_f.QuadPart ? static_cast<double>(qpc) * 1000.0 / static_cast<double>(s_f.QuadPart) : 0.0;
}
void* SafeDropItem(void* player, void* entry, int count)
{
    if (!g_dropItem || !player || !entry || count < 1) { return nullptr; }
    const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    __try { return g_dropItem(player, -1, entry, 0, zero, 0, 1, count, 0); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
// F5a, the gun throw (trace 20261211_1656): the same drop WITH an aim point (R9: a non-zero point -> type 3 + DropByActor, the player
// as thrower) - remove 1, count 1. Null = not resolved / a fault / the game returned none.
void* SafeDropItemAt(void* player, void* entry, const float pt[3])
{
    if (!g_dropItem || !player || !entry) { return nullptr; }
    const float p4[4] = { pt[0], pt[1], pt[2], 0.0f };
    __try { return g_dropItem(player, -1, entry, 0, p4, 0, 1, 1, 0); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
// Hand 0's selected InventoryItem (player+5808: +0 handle, +8 item - SafeHand0Type's read). Null = none / a fault.
void* SafeHand0Item(void* player)
{
    if (!player) { return nullptr; }
    __try {
        const uintptr_t at = reinterpret_cast<uintptr_t>(player) + kHand0SelOff;
        const uintptr_t ref = *reinterpret_cast<const uintptr_t*>(at);
        return ref ? *reinterpret_cast<void* const*>(at + 8) : nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
// The rounds back on the caught gun (F5 READ 2): want = min(saved, the pouch count of its ammo id), written by the game's own setter
// (which also clamps to the clip capacity). 1 = written, 0 = no ammo id, -1 = a fault. *before / *after = the clip around the write.
int SafeGunRestore(void* player, void* inv, int saved, int* total, int* before, int* want, int* after)
{
    *total = *before = *want = *after = -1;
    if (!g_gunSetCount || !g_gunAmmoId || !g_gunPouch || !player || !inv) { return 0; }
    __try {
        void* const info = static_cast<char*>(inv) + kItemCountOff;
        *before = *static_cast<const int*>(info);
        const int* id = g_gunAmmoId(info);
        if (!id) { return 0; }
        *total = g_gunPouch(player, id, 0);
        *want = saved < *total ? saved : *total;
        if (*want < 0) { *want = 0; }
        g_gunSetCount(info, *want);
        *after = *static_cast<const int*>(info);
        return 1;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// +B9EEF0's first 15 bytes (set-aside gamedll 97046bba, read 2026-11-20 (59); control: the same read of +B9B930 == ExecHeadOk's kHead):
// mov [rsp+18h],rbx / push rbp / push rsi / push rdi / sub rsp,0F0h. Mismatch = the drop is off, named at READY.
bool DropHeadOk(const unsigned char* p)
{
    static const unsigned char kHead[15] = { 0x48, 0x89, 0x5C, 0x24, 0x18, 0x55, 0x56, 0x57, 0x48, 0x81, 0xEC, 0xF0, 0x00, 0x00, 0x00 };
    __try {
        for (int i = 0; i < 15; ++i) {
            if (p[i] != kHead[i]) { return false; }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The player's inventory entries + their stack counts (INVKEEP's enumeration, read only). False = incomplete or unreadable.
// + each entry's ItemID (trace 20261121_1627; lh::kNoId when it did not read).
const char* g_invSnapFail = "never run";   // the last InvSnapshot's failing step (logged by the probes)
struct InvSnap {
    int n = 0; void* p[kMaxInv]; int count[kMaxInv]; int id[kMaxInv];
    int skippedNull = 0, skippedCount = 0, noId = 0;   // tolerated: logged, never a failure
};
// An item's ItemID - the game's own stack-match key (InventoryMain add +CD4D60, ida/cd71_ours_out.txt): *(DWORD*)vfunc+432 of the
// item's DESC OBJECT. The desc object: InventoryItem +88; ContainerItem +840 (its header +816, take +A6A280); ItemSpawner +920 (+896,
// take +70EF80). lh::kNoId when the call or the read faults / returns null.
constexpr size_t kInvDescObjOff = 88, kChestDescObjOff = 840, kSpawnerDescObjOff = 920;
using ItemIdFn = const int*(__fastcall*)(void* descObj);
int SafeItemId(void* descObj)
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(descObj);
        const int* p = (*reinterpret_cast<const ItemIdFn*>(vt + 432))(descObj);
        return p ? *p : lh::kNoId;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return lh::kNoId; }
}
bool InvEnumOne(void* cont, int cat, InvVec* v)
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(cont);
        (*reinterpret_cast<const InvEnumFn*>(vt + 120))(cont, v, cat);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool InvCountOf(void* item, int* out)
{
    __try { *out = *reinterpret_cast<const int*>(static_cast<char*>(item) + 64); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool InvSnapshot(InvSnap& s)
{
    s.n = 0; s.skippedNull = 0; s.skippedCount = 0; s.noId = 0;
    uintptr_t g = 0, inv = 0, cont = 0;
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    g_invSnapFail = "ok";
    if (!gd) { g_invSnapFail = "no gamedll"; return false; }
    if (!ReadPtr(reinterpret_cast<uintptr_t>(gd) + DLVR_LID_GD_RVA(kPlayerGlobalRva), &g) || !g) { g_invSnapFail = "player global null"; return false; }
    if (!ReadPtr(g + 1920, &inv) || !inv) { g_invSnapFail = "inventory (+1920) null"; return false; }
    if (!ReadPtr(inv + 2360, &cont) || !cont) { g_invSnapFail = "container (+2360) null"; return false; }
    for (int c = 0; c < 6; ++c) {
        InvVec v = {};
        if (!InvEnumOne(reinterpret_cast<void*>(cont), kInvCats[c], &v)) { g_invSnapFail = "enumeration faulted"; return false; }
        if (v.n && !v.d) { g_invSnapFail = "enumeration returned no buffer"; return false; }
        if (v.n > static_cast<uint32_t>(kMaxInv - s.n)) {
            free(v.d);
            g_invSnapFail = "over 512 entries";
            return false;
        }
        // Tolerant, as upstream (and invkeep's Fingerprint): a null entry is skipped, an entry whose ItemID does not read is
        // KEPT with lh::kNoId. The interim build made either case fail the whole snapshot -> "FAILED 0" on every probe
        // (log 20261211_163401). Only an unreadable stack count is skipped, and counted.
        for (uint32_t i = 0; i < v.n; ++i) {
            uintptr_t entry = 0;
            int cnt = 0;
            if (!ReadPtr(reinterpret_cast<uintptr_t>(v.d) + static_cast<uintptr_t>(i) * sizeof(void*), &entry) || !entry) {
                ++s.skippedNull;
                continue;
            }
            if (!InvCountOf(reinterpret_cast<void*>(entry), &cnt) || cnt < 0) { ++s.skippedCount; continue; }
            const int id = SafeItemId(reinterpret_cast<void*>(entry + kInvDescObjOff));
            if (id == lh::kNoId) { ++s.noId; }
            s.p[s.n] = reinterpret_cast<void*>(entry); s.count[s.n] = cnt; s.id[s.n] = id; ++s.n;
        }
        free(v.d);   // the game's realloc'd buffer - one ucrtbase heap (invkeep.cpp:217)
    }
    return true;
}
// BP1: the game's own count (+BD1810..: category 4, both quick-slot words negative)
bool PackCountOne(uintptr_t entry, int* n)
{
    __try {
        if (*reinterpret_cast<const short*>(entry + 0x112) < 0 && *reinterpret_cast<const short*>(entry + 0x110) < 0) { ++*n; }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool IsVt(void* obj, uintptr_t vt)
{
    uintptr_t v = 0;
    return obj && vt && ReadPtr(reinterpret_cast<uintptr_t>(obj), &v) && v == vt;
}
int State(void* obj)
{
    int s = -1;
    return ReadI32(reinterpret_cast<uintptr_t>(obj) + kStateOff, &s) ? s : -1;
}

void MulRot(const float m[12], const float v[3], float out[3])
{
    for (int r = 0; r < 3; ++r) { out[r] = m[r * 4 + 0] * v[0] + m[r * 4 + 1] * v[1] + m[r * 4 + 2] * v[2]; }
}
void MulPoint(const float m[12], const float v[3], float out[3])
{
    MulRot(m, v, out);
    for (int r = 0; r < 3; ++r) { out[r] += m[r * 4 + 3]; }
}

// +B9B930's first 16 bytes (set-aside gamedll 97046bba, 2026-11-18; control +B9BBB0 read looting's kNearbyBytes): test rdx,rdx /
// jz rel32 / push rbp / push rsi / push rdi / sub rsp,40h. The jz's rel32 (bytes 5-8) is not compared (another build may move its
// target); everything else must match, or the execute is never called (called, not patched).
bool ExecHeadOk(const unsigned char* p)
{
    static const unsigned char kHead[16] = { 0x48, 0x85, 0xD2, 0x0F, 0x84, 0x02, 0x02, 0x00, 0x00, 0x55, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x40 };
    __try {
        for (int i = 0; i < 16; ++i) {
            if (i >= 5 && i <= 8) { continue; }
            if (p[i] != kHead[i]) { return false; }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// +EF4340's first 14 bytes (set-aside gamedll 97046bba, read 2026-11-19 with scratchpad rvabytes.py; the same read of +B9B930 matched
// kHead above = the control): mov [rsp+20h],rbx / push rbp / push r14 / push r15 / sub rsp,30h. Mismatch = the jump is off, named.
bool PlayStageHeadOk(const unsigned char* p)
{
    static const unsigned char kHead[14] = { 0x48, 0x89, 0x5C, 0x24, 0x20, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x30 };
    __try {
        for (int i = 0; i < 14; ++i) {
            if (p[i] != kHead[i]) { return false; }
        }
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Resolve once: the engine exports by name, the execute, the two vtables by RTTI name. Refuses by name.
bool Ready()
{
    if (g_ready != 0) { return g_ready == 1; }
    const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!en || !gd || !HandCarryReady()) { return false; }   // not mapped yet / hand-carry not resolved yet: retried
    g_setLocal = reinterpret_cast<SetLocalFn>(GetProcAddress(en, "?SetElementLocalMatrix@IModelObject@@QEAAXHAEBVmtx34@@@Z"));
    g_getLocal = reinterpret_cast<GetLocalFn>(GetProcAddress(en, "?GetElementLocalMatrix@IModelObject@@QEBAAEBVmtx34@@H@Z"));
    g_getId = reinterpret_cast<GetIdFn>(GetProcAddress(en, "?GetElementID@IModelObject@@QEBAHPEBD@Z"));
    g_getWorldElem = reinterpret_cast<GetWorldElemFn>(GetProcAddress(en, "?GetElementWorldMatrix@IModelObject@@QEBAAEBVmtx34@@H@Z"));
    g_getParent = reinterpret_cast<GetParentFn>(GetProcAddress(en, "?GetElementParent@IModelObject@@QEBAHH@Z"));
    g_getMeshName = reinterpret_cast<GetMeshNameFn>(GetProcAddress(en, "?GetMeshName@IModelObject@@QEBA?AV?$string_base@D@ttl@@XZ"));
    g_getXform = reinterpret_cast<GetXformFn>(GetProcAddress(en, "?GetWorldXform@IControlObject@@QEBAAEBVmtx34@@XZ"));
    g_getParentMesh = reinterpret_cast<GetParentMeshFn>(GetProcAddress(en, "?GetParentMeshElement@IControlObject@@QEBAHXZ"));
    g_getExtents = reinterpret_cast<GetExtentsFn>(GetProcAddress(en, "?GetExtentsInWorld@IControlObject@@QEBAAEBVextents@@XZ"));
    // not in `missing`: without it only the carried item's category is left alone (named below)
    g_physBind = reinterpret_cast<PhysicsBindFn>(GetProcAddress(en, "?PhysicsBind@IControlObject@@QEAAPEAVIPhysicsBind@@XZ"));
    // not in `missing` either: without them the carried item rides the holder (the animation's hand) as before - named below.
    // The same export strings ItemCtlPlace / ResolveAccessors resolve (boneblend.cpp ItemCtlPlace, the element-count lookup).
    g_setWorld = reinterpret_cast<SetWorldFn>(GetProcAddress(en, "?SetElementWorldMatrix@IModelObject@@QEAAXHAEBVmtx34@@@Z"));
    g_elemNum = reinterpret_cast<ElemNumFn>(GetProcAddress(en, "?GetElementsNumber@IModelObject@@QEBAHXZ"));
    const uintptr_t gdb = reinterpret_cast<uintptr_t>(gd);
    int s1 = -1, s2 = -1;
    g_vtContainer = RttiFindVtable(gdb, ".?AVComplexContainer@@", 0, &s1);
    g_vtItem = RttiFindVtable(gdb, ".?AVContainerItem@@", 0, &s2);
    g_execute = reinterpret_cast<ExecuteFn>(gdb + DLVR_LID_GD_RVA(kExecuteRva));
    const bool headOk = ExecHeadOk(reinterpret_cast<const unsigned char*>(g_execute));
    {
        void* ps = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kPlayStageRva));
        g_playStage = PlayStageHeadOk(static_cast<const unsigned char*>(ps)) ? reinterpret_cast<PlayStageFn>(ps) : nullptr;
    }
    const char* missing = !g_setLocal ? "SetElementLocalMatrix" : !g_getLocal ? "GetElementLocalMatrix" : !g_getId ? "GetElementID"
                        : !g_getWorldElem ? "GetElementWorldMatrix" : !g_getParent ? "GetElementParent"
                        : !g_getMeshName ? "GetMeshName" : !g_getXform ? "GetWorldXform" : !g_getParentMesh ? "GetParentMeshElement"
                        : !g_getExtents ? "GetExtentsInWorld" : !g_vtContainer ? "ComplexContainer vtable (RTTI)"
                        : !g_vtItem ? "ContainerItem vtable (RTTI)" : !headOk ? "the execute's code" : nullptr;
    if (missing) {
        InterlockedExchange(&g_ready, -1);
        // [PROBE: LIDHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("lidhand: [LIDHAND] REFUSED - %s not found (RTTI stages container %d item %d) - lids open the game's way", missing, s1, s2);
        return false;
    }
    // WORLD ITEMS (trace 20261120_2210): each class by RTTI; a missing one disables only that kind (named). Not in `missing`.
    {
        int t[5] = { -1, -1, -1, -1, -1 };
        g_vtDropped = RttiFindVtable(gdb, ".?AVDroppedItem@@", 0, &t[0]);
        g_vtFlare = RttiFindVtable(gdb, ".?AVFlare@@", 0, &t[1]);
        g_vtSpawner = RttiFindVtable(gdb, ".?AVItemSpawner@@", 0, &t[2]);
        g_vtSpawnerR = RttiFindVtable(gdb, ".?AVItemSpawnerRandom@@", 0, &t[3]);
        g_vtSpawnerC = RttiFindVtable(gdb, ".?AVChallengeItemSpawner@@", 0, &t[4]);
        int tDoor = -1;
        g_vtDoor = RttiFindVtable(gdb, ".?AVDoorDI@@", 0, &tDoor);   // D0: the door probe (0 = no DOOR lines)
        g_vtMovie = RttiFindVtable(gdb, ".?AVInteractiveMovieTrigger@@", 0, &tDoor);
        void* dp = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kDropItemRva));
        g_dropItem = DropHeadOk(static_cast<const unsigned char*>(dp)) ? reinterpret_cast<DropItemFn>(dp) : nullptr;
        g_setXform = reinterpret_cast<SetXformFn>(GetProcAddress(en, "?SetWorldXform@IControlObject@@QEAAXAEBVmtx34@@@Z"));
        // D1 probe v2 (log only; missing = the PART lines say so, nothing else changes)
        g_elemName = reinterpret_cast<ElemNameFn>(GetProcAddress(en, "?GetElementNameCStr@IModelObject@@QEBAPEBDH@Z"));
        g_elemExtLocal = reinterpret_cast<ElemExtLocalFn>(GetProcAddress(en, "?GetElementExtentsLocal@IModelObject@@QEBA?AVextents@@H@Z"));
        auto rv = [gdb](uintptr_t v) { return static_cast<unsigned long long>(v ? v - gdb : 0); };
        // [PROBE: LIDHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("lidhand: [LIDHAND] WORLD ITEMS (logged unconditionally) - DroppedItem vt +%llX (want +153F4E0), Flare +%llX (want +1792720), "
            "ItemSpawner +%llX (want +1546CB0), ItemSpawnerRandom +%llX (want +15485A8), ChallengeItemSpawner +%llX (want +171EA00) "
            "[0 = not found, that kind is not taken; RTTI stages %d %d %d %d %d] | DropItem +%llX %s | SetWorldXform %s",
            rv(g_vtDropped), rv(g_vtFlare), rv(g_vtSpawner), rv(g_vtSpawnerR), rv(g_vtSpawnerC), t[0], t[1], t[2], t[3], t[4],
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kDropItemRva)),
            g_dropItem ? "ON (a let-go chest / placed item is dropped with physics)"
                       : "*** OFF - its code does not match the Steam bytes (EGL has no row): a let-go chest / placed item goes home ***",
            g_setXform ? "found" : "*** MISSING - a dropped item stays where the game's drop puts it ***");
    }
    // CARRIED OBJECTS (trace 20261126_1500): each class / call on its own; a missing one disables only itself (named). Not in `missing`.
    {
        int t[3] = { -1, -1, -1 };
        g_vtExploding = RttiFindVtable(gdb, ".?AVExplodingObject@@", 0, &t[0]);
        g_vtHeavy = RttiFindVtable(gdb, ".?AVHeavyObject@@", 0, &t[1]);
        g_vtHeavySpawner = RttiFindVtable(gdb, ".?AVHeavyObjectsSpawner@@", 0, &t[2]);
        void* ss = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kSmartSetRva));
        g_smartSet = SmartSetHeadOk(static_cast<const unsigned char*>(ss)) ? reinterpret_cast<SmartSetFn>(ss) : nullptr;
        void* ig = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kIgnoreRva));
        g_ignorePlayer = IgnoreHeadOk(static_cast<const unsigned char*>(ig)) ? reinterpret_cast<IgnoreFn>(ig) : nullptr;
        g_replInterval = reinterpret_cast<ReplIntervalFn>(GetProcAddress(en, "?ReplSetLocalReplicationInterval@IGSObject@@QEAAXMM@Z"));
        auto rv = [gdb](uintptr_t v) { return static_cast<unsigned long long>(v ? v - gdb : 0); };
        // [PROBE: CARRYHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("lidhand: [CARRYHAND] CARRIED OBJECTS (logged unconditionally) - ExplodingObject vt +%llX (want +1671E80), HeavyObject +%llX "
            "(want +16EA498), HeavyObjectsSpawner +%llX (want +16EBA28) [0 = not found, that class is not taken by hand; RTTI stages %d %d "
            "%d] | throw credit +%llX %s | player ignore +%llX %s | ReplSetLocalReplicationInterval %s | physics ON + velocity: vfuncs "
            "+%zu / +%zu / +%zu (no address) | velocity = the hand's 1:1, capped %.1f m/s, fastest >= 30 ms span in the last %.0f ms",
            rv(g_vtExploding), rv(g_vtHeavy), rv(g_vtHeavySpawner), t[0], t[1], t[2],
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kSmartSetRva)),
            g_smartSet ? "ON" : "*** OFF - its code does not match the Steam bytes: a thrown object is credited to nobody ***",
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kIgnoreRva)),
            g_ignorePlayer ? "ON" : "*** OFF - its code does not match: the object may hit the player as it leaves the hand ***",
            g_replInterval ? "found" : "*** MISSING - not called ***", kPhysNameVfuncOff, kSetLinVelVfuncOff, kGetLinVelVfuncOff,
            lh::kCarryMaxSpeed, kCarryVelWindowMs);
    }
    // THE GRIP THROW's CATCH (plan 2026-12-11 Task 7, trace 20261211_1500): each call on its own; not in `missing`.
    {
        g_dropByActor = gdb + DLVR_LID_GD_RVA(kDropByActorRva);
        void* sp = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kSelectSlotRva));
        // The hold after a throw (weaponhold.cpp, trace 20261211_1250) may have detoured the entry first: our jmp, its calls OTHER.
        g_selectSlot = (SelectSlotHeadOk(static_cast<const unsigned char*>(sp)) || WeaponHoldLive()) ? reinterpret_cast<SelectSlotFn>(sp)
                                                                                                    : nullptr;
        // Fix list F1 / F3b (trace 20261211_1420): each refused on its own by its entry bytes, named below.
        void* un = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kUnignoreRva));
        g_unignore = HeadIs(un, kUnignoreHead, 16) ? reinterpret_cast<UnignoreFn>(un) : nullptr;
        void* ui = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kUpdateItemRva));
        g_updateItem = HeadIs(ui, kUpdateItemHead, 16) ? reinterpret_cast<UpdateItemFn>(ui) : nullptr;
        // [PROBE: GRIPTHROW] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("lidhand: [GRIPTHROW] CATCH READY (logged unconditionally) - weapon_throw_grip %d | stop call = the item's vfunc +%zu, made only "
            "when it is +%llX (else no catch, named) | quick-slot select +%llX %s | reach %.2f m (loot_reach_m), in the air only, backstop "
            "%.0f ms | F3a: the take stamp +%zu written back %.1f s after the stop; a right catch is drawn once the game has removed the "
            "thrown weapon and its own take accepts it | F1: player ignore %.1f s over the flight (+%llX %s), removed by +%llX %s | F3b: "
            "UpdateItem(hand 0, immediate) +%llX %s",
            WeaponThrowGrip ? 1 : 0, kDropByActorSlot, static_cast<unsigned long long>(DLVR_LID_GD_RVA(kDropByActorRva)),
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kSelectSlotRva)),
            g_selectSlot ? "ON" : "*** OFF - its code does not match the Steam bytes: a right catch is taken into the inventory, not "
                                  "selected ***",
            LootReachM, dlvr::wcatch::kMaxTrackMs, kDropTakeTimeOff, kTakeBackdateSec, kCatchIgnoreSec,
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kIgnoreRva)), g_ignorePlayer ? "ON" : "*** OFF (its code does not match) ***",
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kUnignoreRva)),
            g_unignore ? "ON" : "*** OFF - its code does not match: the game's own expiry ends the ignore (3 s) ***",
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kUpdateItemRva)),
            g_updateItem ? "ON" : "*** OFF - its code does not match: the game's 0.2 s count-down draws the caught weapon ***");
    }
    // F5a, THE GUN THROW (trace 20261211_1656): each call by its entry bytes; all four needed, else the gun throw is OFF (named).
    {
        void* sc = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kGunSetCountRva));
        g_gunSetCount = HeadIs(sc, kGunSetCountHead, 22) ? reinterpret_cast<GunSetCountFn>(sc) : nullptr;
        void* ai = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kGunAmmoIdRva));
        g_gunAmmoId = HeadIs(ai, kGunAmmoIdHead, 21) ? reinterpret_cast<GunAmmoIdFn>(ai) : nullptr;
        void* pc = reinterpret_cast<void*>(gdb + DLVR_LID_GD_RVA(kGunPouchRva));
        g_gunPouch = HeadIs(pc, kGunPouchHead, 22) ? reinterpret_cast<GunPouchFn>(pc) : nullptr;
        g_gunOk = g_dropItem && g_gunSetCount && g_gunAmmoId && g_gunPouch;
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=FLAT  log-only=no
        LOG("lidhand: [GRIPTHROW] GUN THROW %s (logged unconditionally) - weapon_throw_grip %d | DropItem +%llX %s | SetCount +%llX %s | "
            "ammo id +%llX %s | pouch +%llX %s | a free right-grip press with a gun (FireWeaponVis, types 18-24 / 32 / 34; 37 the "
            "crossbow refused) let go at >= throw_release_speed %.2f m/s forward-or-up (peak of 100 ms, span melee_swing_window_ms "
            "%.0f) -> the hold armed, the flight watched, DropItem with an aim point %.0f m along the hand's world velocity; a catch "
            "puts min(saved, pouch) rounds back",
            g_gunOk ? "READY" : "*** OFF ***", WeaponThrowGrip ? 1 : 0,
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kDropItemRva)),
            g_dropItem ? "ON" : "*** OFF (its code does not match - Epic has no row) ***",
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kGunSetCountRva)), g_gunSetCount ? "ON" : "*** OFF (its code does not match) ***",
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kGunAmmoIdRva)), g_gunAmmoId ? "ON" : "*** OFF (its code does not match) ***",
            static_cast<unsigned long long>(DLVR_LID_GD_RVA(kGunPouchRva)), g_gunPouch ? "ON" : "*** OFF (its code does not match) ***",
            ThrowReleaseSpeed, MeleeSwingWindowMs, kGunAimM);
    }
    // THE INSTANCE CHECK's exports (trace 20261125_1610 v2) - written BEFORE g_ready = 1, read only after it. NOT in `missing`: without
    // them the check is OFF and remembered lids are trusted by address as before (named on the INSTANCE CHECK line below).
    g_objId = reinterpret_cast<ObjIdFn>(GetProcAddress(en, "?GetID@IGSObject@@QEBAHXZ"));
    g_objDying = reinterpret_cast<ObjFlagFn>(GetProcAddress(en, "?IsDestroying@IGSObject@@QEBA_NXZ"));
    g_objDead = reinterpret_cast<ObjFlagFn>(GetProcAddress(en, "?IsDestroyed@IGSObject@@QEBA_NXZ"));
    InterlockedExchange(&g_ready, 1);
    // [PROBE: LIDHAND] gate=lid_by_hand  site=FLAT  log-only=no
    LOG("lidhand: [LIDHAND] READY - ComplexContainer vt +%llX (want +165A950 Steam), ContainerItem vt +%llX (want +165BA58), execute "
        "+%llX, %d lid rows + %d clip rows (%d frames) + %d grip-loot meshes (lid_open_frac %.2f) | open jump +%llX %s | carried-item "
        "category %s | drawn-hand placement %s",
        static_cast<unsigned long long>(g_vtContainer - gdb),
        static_cast<unsigned long long>(g_vtItem - gdb), static_cast<unsigned long long>(DLVR_LID_GD_RVA(kExecuteRva)), kRows,
        kClipRows, kLidClipFrameCount, static_cast<int>(sizeof(kGripLootMeshes) / sizeof(kGripLootMeshes[0])),
        LidOpenFrac, static_cast<unsigned long long>(DLVR_LID_GD_RVA(kPlayStageRva)),
        g_playStage ? "ON (the lid's pose goes straight to open at the open point, ours eases it there)"
                    : "OFF - its code does not match the Steam bytes (EGL has no row): the open plays the game's clip from its start",
        g_physBind ? "ON (2048 while in the hand - the headroom check no longer sees it)"
                   : "OFF - IControlObject::PhysicsBind not exported by this engine: the item keeps its own category (may crouch)",
        (g_setWorld && g_elemNum) ? "ON (the carried item follows the DRAWN hand's grip socket each tick, like the weapons)"
                                  : "OFF - SetElementWorldMatrix / GetElementsNumber not exported: the item rides the animation's holder");
    {
        const uintptr_t enb = reinterpret_cast<uintptr_t>(en);
        auto er = [enb](const void* p) { return static_cast<unsigned long long>(p ? reinterpret_cast<uintptr_t>(p) - enb : 0); };
        // [PROBE: LIDHAND] gate=lid_by_hand  site=FLAT  log-only=no
        LOG("lidhand: [LIDHAND] INSTANCE CHECK (logged unconditionally) - %s | GetID +%llX (want +252080), IsDestroying +%llX (want "
            "+252250), IsDestroyed +%llX (want +252280) [0 = not exported]",
            (g_objId && g_objDying && g_objDead)
                ? "ON - every remembered lid is checked against the object itself each tick (its id + destroying / destroyed flags); a "
                  "container rebuilt at the same address is identified afresh (trace 20261125_1610)"
                : "*** OFF - an export is missing: remembered lids are trusted by address, as before ***",
            er(reinterpret_cast<const void*>(g_objId)), er(reinterpret_cast<const void*>(g_objDying)),
            er(reinterpret_cast<const void*>(g_objDead)));
    }
    return true;
}

// HUD thread: is `obj` a lid container? -> its doors' rows + bones (the count returned; 0 = not a lid), cached per object pointer.
// Hinge rows first, then CLIP rows (trace 20261121_2145). *loot = a grip-loot mesh (a purse) with no row.
// gid / gidOk = obj's IGSObject id read NOW (it is live: the game's gather just returned it, this call) - trace 20261125_1610 v2.
int LidIdentity(void* obj, int* rows, int* bones, bool* loot, int gid, bool gidOk)
{
    *loot = false;
    for (IdCache& c : g_idc) {
        if (c.obj != obj) { continue; }
        if (lh::CacheHitStale(c.gidOk, c.gid, gidOk, gid)) {
            // THE TESTER's SLEEP (evidence/tester_20261124_223836_lidhand): a different container built into a freed block at the same
            // address - its rows / bones must come from ITS mesh, not from the object that lived here before.
            const LONG n = InterlockedIncrement(&g_nStaleId);
            if (n <= 16) {
                // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("lidhand: [LIDHAND] STALE IDENTITY - object %p: cached as %s (id %d), the live object here has id %d -> identified "
                    "afresh from its own mesh (%ld of 16 logged)", obj, c.n > 0 ? RowObject(c.row[0]) : c.loot ? "a grip-loot mesh"
                    : "not a lid", c.gid, gid, n);
            }
            c = IdCache{};
            break;
        }
        for (int d = 0; d < c.n; ++d) { rows[d] = c.row[d]; bones[d] = c.bone[d]; }
        *loot = c.loot;
        return c.n;
    }
    char mesh[96] = {};
    int r = -1, b = -1;   // the FIRST door found (the logs below name it, as before)
    int nd = 0, drow[kMaxDoors] = { -1, -1 }, dbone[kMaxDoors] = { -1, -1 };
    const bool haveName = SafeMeshName(obj, mesh, sizeof(mesh));
    // The BASE name (trace docs/traces/20261118_1849_lid_mesh_name.md; RUN LH1 matched nothing): GetMeshName returns the FILE name,
    // "furniture_chest_anm.msh" (OUR dynamic_objects_containers.scr), so the folder and the extension go before the compare.
    char base[96] = {};
    if (haveName) {
        const char* s = mesh;
        for (const char* q = mesh; *q; ++q) { if (*q == '/' || *q == '\\') { s = q + 1; } }
        strncpy_s(base, sizeof(base), s, _TRUNCATE);
        char* dot = strrchr(base, '.');
        if (dot) { *dot = 0; }
    }
    // EVERY row of this mesh (trace 20261121_1549: a 2-door object has one row per door); a row whose bone the object lacks is skipped
    int rowByName = -1;
    for (int i = 0; haveName && i < kRows + kClipRows; ++i) {
        if (ClipRowOff(i)) { continue; }   // switched off (trace 20261121_2235) - matches nothing
        const char* rmesh = IsClipRow(i) ? ClipRow(i).mesh : kLidHinges[i].mesh;
        const char* rbone = IsClipRow(i) ? ClipRow(i).bone : kLidHinges[i].bone;
        if (_stricmp(base, rmesh) == 0) {
            int id = -1;
            if (SafeElemId(obj, rbone, &id) && id >= 0) {
                if (r < 0) { r = i; b = id; }
                if (nd < kMaxDoors) { drow[nd] = i; dbone[nd] = id; ++nd; }
            } else if (rowByName < 0) {
                rowByName = i;
            }
        }
    }
    bool isLoot = false;
    for (const char* m : kGripLootMeshes) { isLoot = isLoot || (r < 0 && rowByName < 0 && haveName && _stricmp(base, m) == 0); }
    static LONG s_firstCc = 0;
    if (InterlockedIncrement(&s_firstCc) == 1) {
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FIRST ComplexContainer gathered (logged unconditionally): object %p mesh '%s' (base '%s') -> %s", obj,
            haveName ? mesh : "(name not read)", base, r >= 0 ? RowObject(r) : rowByName >= 0 ? "a lid row, but its lid bone is missing"
            : isLoot ? "a grip-loot mesh" : "not a lid row");
    }
    if (isLoot) {
        static LONG s_lootSaid = 0;
        if (InterlockedIncrement(&s_lootSaid) <= 4) {
            // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [LIDHAND] FIRST grip-loot container seen: object %p mesh '%s' - a grip press with the hand on it calls the "
                "game's open (the loot) (%ld of 4 logged)", obj, mesh, s_lootSaid);
        }
    } else if (r < 0 && rowByName >= 0) {
        static LONG s_noBone[kRows + kClipRows] = {};
        if (InterlockedIncrement(&s_noBone[rowByName]) == 1) {
            // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [LIDHAND] ROW MATCHED BUT NO LID BONE - object %p mesh '%s' = row %s, bone '%s' not found in it - not a lid",
                obj, mesh, RowObject(rowByName), IsClipRow(rowByName) ? ClipRow(rowByName).bone : kLidHinges[rowByName].bone);
        }
    } else if (r < 0) {
        static char s_said[16][64] = {};
        static int  s_nSaid = 0;
        bool known = false;
        for (int k = 0; k < s_nSaid && !known; ++k) { known = _stricmp(s_said[k], base) == 0; }
        if (!known && s_nSaid < 16) {
            strncpy_s(s_said[s_nSaid++], sizeof(s_said[0]), base, _TRUNCATE);
            // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [LIDHAND] NOT A LID ROW - a ComplexContainer with mesh '%s' (base '%s') matches no row (%d of 16 names logged)",
                haveName ? mesh : "(name not read)", base, s_nSaid);
        }
    }
    g_idc[g_idcNext] = { obj, nd, { drow[0], drow[1] }, { dbone[0], dbone[1] }, isLoot, gid, gidOk };
    g_idcNext = (g_idcNext + 1) % static_cast<int>(sizeof(g_idc) / sizeof(g_idc[0]));
    for (int d = 0; d < nd; ++d) {
        static LONG s_saidRow[kRows + kClipRows] = {};
        const int rr = drow[d];
        if (InterlockedIncrement(&s_saidRow[rr]) == 1) {
            if (IsClipRow(rr)) {
                // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("lidhand: [LIDHAND] FIRST %s seen: object %p mesh %s, bone %s = element %d (clip, %d frames, open pose at frame %d)"
                    " | door %d of %d", RowObject(rr), obj, mesh, ClipRow(rr).bone, dbone[d], ClipRow(rr).nFrames, ClipRow(rr).openFrame,
                    d + 1, nd);
            } else {
                // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("lidhand: [LIDHAND] FIRST %s seen: object %p mesh %s, lid bone %s = element %d (hinge axis %.3f %.3f %.3f, open %.2f deg)"
                    " | door %d of %d", kLidHinges[rr].object, obj, mesh, kLidHinges[rr].bone, dbone[d], kLidHinges[rr].axis[0],
                    kLidHinges[rr].axis[1], kLidHinges[rr].axis[2], kLidHinges[rr].openDeg, d + 1, nd);
            }
        }
    }
    for (int d = 0; d < nd; ++d) { rows[d] = drow[d]; bones[d] = dbone[d]; }
    *loot = isLoot;
    return nd;
}

bool HandWorldPos(int side, float out[3])
{
    float rot[9];
    long long qpc = 0;
    return RigGripWorldRead(side, out, rot, &qpc);
}

// The right hand at the right shoulder: bownock.cpp's HandInShoulder (the holster's zone, its 1.2x exit). The left hand: the same
// zone mirrored to the left shoulder (my call - the left holster's own flag belongs to its poll).
bool InShoulder(int side)
{
    static bool s_in[2] = {};
    XrPosef head{}, grip{};
    if (!GetHeadPose(head) || !GetControllerGripPose(side == 0 ? kRightHand : kLeftHand, grip)) { s_in[side] = false; return false; }
    const float hp[3] = { head.position.x, head.position.y, head.position.z };
    const float hq[4] = { head.orientation.x, head.orientation.y, head.orientation.z, head.orientation.w };
    const float gp[3] = { grip.position.x, grip.position.y, grip.position.z };
    float lv[3];
    // mirrorX for the left hand (final review I1, trace 20261120_1510): the direction-free frame is aligned to the centre tested below.
    HolsterZoneLocal(kHolsterShoulder, kHolsterCallerBow, hp, hq, gp, lv, side == 1);
    const float cx = side == 0 ? HolsterCenterX : -HolsterCenterX;
    const float dx = lv[0] - cx, dy = lv[1] - HolsterCenterY, dz = lv[2] - HolsterCenterZ;
    const float d2 = dx * dx + dy * dy + dz * dz;
    const float exitR = HolsterRadius * holster::kExitScale;
    if (s_in[side]) { if (d2 > exitR * exitR) { s_in[side] = false; } }
    else if (d2 < HolsterRadius * HolsterRadius) { s_in[side] = true; }
    return s_in[side];
}

int VestStowZone(int side, float local[3], bool& tracked)
{
    XrPosef head{}, grip{};
    tracked = GetHeadPose(head) && GetControllerGripPose(side == 0 ? kRightHand : kLeftHand, grip);
    if (!tracked) { return -1; }
    const holster::Vec3 p = holster::LocalOffset({ head.position.x, head.position.y, head.position.z },
        head.orientation.x, head.orientation.y, head.orientation.z, head.orientation.w,
        { grip.position.x, grip.position.y, grip.position.z });
    local[0] = p.x; local[1] = p.y; local[2] = p.z;
    float d[4], r[4];
    const float zero[3] = {};
    for (int i = 0; i < 4; ++i) {
        d[i] = weaponholster::DistanceSquared(local, VestStowZones[i], zero);
        r[i] = VestStowZones[i][3];
    }
    return weaponholster::NearestZone(d, r);
}

// keyed by (object, row): the two doors of one object are two lids (trace 20261121_1549)
int FindLidSlot(void* obj, int row)
{
    for (int i = 0; i < kMaxLids; ++i) { if (g_lids[i].obj == obj && g_lids[i].row == row) { return i; } }
    return -1;
}
int NewLidSlot(void* obj, int row, int bone)
{
    int i = FindLidSlot(obj, row);
    if (i >= 0) { return i; }
    for (int k = 0; k < kMaxLids; ++k) {
        if (!g_lids[k].obj || !g_lids[k].writing) {
            if (g_hand[0].lid == k || g_hand[1].lid == k) { continue; }
            g_lids[k] = LidState{};
            g_lids[k].obj = obj; g_lids[k].row = row; g_lids[k].bone = bone;
            // its id (trace 20261125_1610 v2) - obj comes from this tick's snapshot of the game's gather, so it is the live object;
            // a dying one is not given an id (the next tick's check drops it)
            int id = -1;
            bool dying = false;
            if (ObjIdentity(obj, &id, &dying) && !dying) { g_lids[k].gid = id; g_lids[k].gidOk = true; }
            return k;
        }
    }
    return -1;
}

// The lid's current angle from its own local (our write or the game's clip), about the row's axis.
bool LidNowDeg(const LidState& L, float* deg)
{
    float cur[12];
    if (!SafeLocal(L.obj, L.bone, cur)) { return false; }
    if (IsClipRow(L.row)) {   // a clip row: the frame position nearest the bone's current local (trace 20261121_2145)
        *deg = lh::ClipTFromLocal(ClipFramesOf(L.row), ClipRow(L.row).nFrames, cur);
        return true;
    }
    *deg = lh::LidAngleFromLocal(kLidHinges[L.row].rest, cur, kLidHinges[L.row].axis);
    return true;
}

// The hinge in world: pivot = parent world x the rest translation, axis = parent world rotation x the row's axis. A clip row: its rest
// pivot and first-20-deg axis (the GRAB log and the 2-door leaf tie-break only - never the write).
bool HingeWorld(const LidState& L, float pivotW[3], float axisW[3])
{
    float pw[12];
    if (!SafeParentWorld(L.obj, L.bone, pw)) { return false; }
    MulPoint(pw, RowPivot(L.row), pivotW);
    MulRot(pw, RowAxis(L.row), axisW);
    return true;
}

// The row's local at `deg` (a hinge: R(axis, deg) . rest; a clip row: the clip frame at t = deg).
void RowLocal(int row, float deg, float out[12])
{
    if (IsClipRow(row)) { lh::ClipLocalAt(ClipFramesOf(row), ClipRow(row).nFrames, deg, out); return; }
    lh::LidLocal(kLidHinges[row].rest, kLidHinges[row].axis, deg, out);
}

void WriteLid(LidState& L, float deg)
{
    float now[12], want[12];
    // read back first: anything that changed the local since our last write is counted (§13.3 ruling)
    if (SafeLocal(L.obj, L.bone, now) && L.writing) {
        float last[12];
        RowLocal(L.row, L.deg, last);
        float worst = 0.0f;
        for (int k = 0; k < 12; ++k) { worst = std::fmax(worst, std::fabs(now[k] - last[k])); }
        if (worst > 1.0e-4f) {
            InterlockedIncrement(&g_nOverwrite);
            if (!L.overwriteSaid) {
                L.overwriteSaid = true;
                // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("lidhand: [LIDHAND] OVERWRITE - %s %p: the lid's local differs from our last write by %.4f (something else writes "
                    "it between ticks; logged once per lid, counted)", RowObject(L.row), L.obj, worst);
            }
        }
    }
    RowLocal(L.row, deg, want);
    if (SafeSetLocal(L.obj, L.bone, want)) { L.deg = deg; L.writing = deg > 0.05f || L.hold; }
}

// ---- THE FREE LIFT (trace 20261122_1830) ----
// At the grab: the cover's world now, in the drawn holder's frame (freeRel), and the rim centre's world at the row's rest (frame 0).
// False = no drawn hand pose / the local unread (the grab is refused and named by the caller).
bool FreeGrab(int side, LidState& L, const float pw[12])
{
    HandState& H = g_hand[side];
    const int ri = FreeRim(L.row);
    float D[12], cur[12];
    if (ri < 0 || !RigDrawnHolderRead(side, D) || !SafeLocal(L.obj, L.bone, cur)) { return false; }
    float Wb[12], Di[12], L0[12], W0[12];
    lh::Compose34(pw, cur, Wb);
    lh::InvRigid34(D, Di);
    lh::Compose34(Di, Wb, H.freeRel);
    RowLocal(L.row, 0.0f, L0);
    lh::Compose34(pw, L0, W0);
    MulPoint(W0, kLidRims[ri].centre, H.freeRestC);
    H.free = true;
    H.freeSaidNoHolder = false;
    return true;
}

// The let-go: CLOSED and lifted past lh::kFreeLiftOpenM -> the game's own execute + open jump, our write of the clip's LAST frame (the
// game's leaning end pose) once, then the game's own pose; CLOSED and not lifted -> frame 0 (rest) written once; already OPENED -> its
// last frame once. alive = the container still is one (else nothing is touched).
void FreeRelease(int side, int lidIdx, const char* why, bool alive)
{
    HandState& H = g_hand[side];
    LidState& L = g_lids[lidIdx];
    const char* sn = side == 0 ? "right" : "left";   // (kSideName is defined further down)
    H.lid = -1;
    H.free = false;
    if (!alive) {
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FREE LIFT RELEASE %s hand: %s - the container is gone, nothing written", sn, RowObject(L.row));
        L = LidState{};
        return;
    }
    const int ri = FreeRim(L.row);
    float cur[12], pw[12], Wb[12], nowC[3] = {};
    const bool read = ri >= 0 && SafeLocal(L.obj, L.bone, cur) && SafeParentWorld(L.obj, L.bone, pw);
    if (read) {
        lh::Compose34(pw, cur, Wb);
        MulPoint(Wb, kLidRims[ri].centre, nowC);
    }
    const float dx = nowC[0] - H.freeRestC[0], dy = nowC[1] - H.freeRestC[1], dz = nowC[2] - H.freeRestC[2];
    const float moved = read ? std::sqrt(dx * dx + dy * dy + dz * dz) : -1.0f;
    const int st0 = State(L.obj);
    L.writing = false;   // our free pose is not a clip frame: no OVERWRITE comparison against it in WriteLid
    L.easing = false;
    if (st0 == kStateClosed && read && lh::FreeLiftOpens(H.freeRestC, nowC)) {
        const bool ok = SafeExecute(g_player, L.obj);
        const int st = State(L.obj);
        InterlockedIncrement(&g_nOpen);
        int key = -1;
        const bool jumped = ok && st == kStateOpened && SafeOpenJump(L.obj, &key);
        WriteLid(L, RowEnd(L.row));
        L.writing = false;
        L.gameClip = true;
        L.checkHold = true;
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FREE LIFT OPEN %s hand: %s %p (%s) - lifted %.3f m (> %.2f): the game's own execute %s -> state %d (want 1) "
            "| open jump (stage key %d): %s | the clip's last frame (%.0f) written once, then the game's pose", sn,
            RowObject(L.row), L.obj, why, moved, lh::kFreeLiftOpenM, ok ? "called" : "*** FAULTED ***", st, key,
            jumped ? "JUMPED to the end pose" : "*** not jumped - the game's clip plays from its start ***", RowEnd(L.row));
    } else if (st0 == kStateOpened) {
        WriteLid(L, RowEnd(L.row));
        L.writing = false;
        L.gameClip = true;
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FREE LIFT RELEASE %s hand: %s %p (%s) - already open, back to its leaning pose (moved %.3f m)",
            sn, RowObject(L.row), L.obj, why, moved);
    } else {
        WriteLid(L, 0.0f);
        L.writing = false;
        L.gameClip = false;
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FREE LIFT BACK ON %s hand: %s %p (%s) - moved %.3f m (open past %.2f; -1 = unread), state %d: the rest "
            "pose written, still closed", sn, RowObject(L.row), L.obj, why, moved, lh::kFreeLiftOpenM, st0);
    }
}

void Publish(void* const* lids, const int* rows, const int* bones, float (*lboxes)[6], int nl, void* const* items,
             float (*iboxes)[6], const int* ikinds, int ni, void* const* loots, float (*lootBoxes)[6], int nloot)
{
    InterlockedIncrement(&g_pubSeq);   // odd: writing
    for (int i = 0; i < nloot; ++i) {
        g_pubLoot[i] = loots[i];
        memcpy(g_pubLootBox[i], lootBoxes[i], sizeof(g_pubLootBox[i]));
    }
    g_pubLootN = nloot;
    for (int i = 0; i < nl; ++i) {
        g_pubLid[i] = lids[i]; g_pubLidRow[i] = rows[i]; g_pubLidBone[i] = bones[i];
        memcpy(g_pubLidBox[i], lboxes[i], sizeof(g_pubLidBox[i]));
    }
    for (int i = 0; i < ni; ++i) {
        g_pubItem[i] = items[i]; g_pubItemKind[i] = ikinds[i];
        memcpy(g_pubItemBox[i], iboxes[i], sizeof(g_pubItemBox[i]));
    }
    g_pubLidN = nl;
    g_pubItemN = ni;
    InterlockedIncrement(&g_pubSeq);   // even: settled
}

struct Snapshot {
    int nl = 0, ni = 0;
    void* lid[kMaxPub]; int row[kMaxPub]; int bone[kMaxPub]; float lbox[kMaxPub][6];
    void* item[kMaxPub]; float ibox[kMaxPub][6]; int ikind[kMaxPub];
    int nloot = 0; void* loot[kMaxPub]; float lootBox[kMaxPub][6];   // grip-loot containers (trace 20261121_2145)
};
bool ReadSnapshot(Snapshot& s)
{
    for (int attempt = 0; attempt < 4; ++attempt) {
        const LONG s0 = g_pubSeq;
        if (s0 & 1) { continue; }
        s.nl = g_pubLidN; s.ni = g_pubItemN;
        for (int i = 0; i < s.nl; ++i) {
            s.lid[i] = g_pubLid[i]; s.row[i] = g_pubLidRow[i]; s.bone[i] = g_pubLidBone[i];
            memcpy(s.lbox[i], g_pubLidBox[i], sizeof(s.lbox[i]));
        }
        for (int i = 0; i < s.ni; ++i) {
            s.item[i] = g_pubItem[i]; s.ikind[i] = g_pubItemKind[i];
            memcpy(s.ibox[i], g_pubItemBox[i], sizeof(s.ibox[i]));
        }
        s.nloot = g_pubLootN;
        for (int i = 0; i < s.nloot; ++i) {
            s.loot[i] = g_pubLoot[i];
            memcpy(s.lootBox[i], g_pubLootBox[i], sizeof(s.lootBox[i]));
        }
        if (g_pubSeq == s0) { return true; }
    }
    return false;
}

const char* kSideName[2] = { "right", "left" };
const char* KindName(lh::ItemKind k)
{
    return k == lh::ItemKind::Chest ? "chest" : k == lh::ItemKind::Spawner ? "placed"
         : k == lh::ItemKind::Carriable ? "carriable" : "dropped";
}

// A chest / placed item let go away from the shoulder, ALREADY HOME (spec 5.4, trace 20261120_2210): the game's take, the entry it added
// or raised (InvDelta over two INVKEEP-path snapshots), the game's drop of exactly that count, the new DroppedItem moved to `Wd` (the
// game's own drop-at-a-matrix idiom, Mac ActorDI::DropInventoryItem) and its flight speed zeroed so it falls. Every outcome is named in
// `out`. An event - never per frame. Game thread.
void TakeAndDrop(void* item, lh::ItemKind kind, const float* Wd, int action, char* out, size_t n)
{
    static InvSnap s_before, s_after;   // ~8 KB each - static (game thread only), not on the stack
    // The carried item's ItemID, read BEFORE the take (trace 20261121_1627): the entry to drop is the one of THIS item (RUN CL1b: the
    // first changed entry was the equipped grappling hook's).
    const int want = SafeItemId(static_cast<char*>(item) + (kind == lh::ItemKind::Spawner ? kSpawnerDescObjOff : kChestDescObjOff));
    const bool snapB = InvSnapshot(s_before);
    const bool took = SafeExecute(g_player, item);
    const bool snapA = InvSnapshot(s_after);
    if (!took) { sprintf_s(out, n, " the game's take (+B9B930, action %d) *** FAULTED *** - nothing dropped", action); return; }
    if (!snapB || !snapA) {
        sprintf_s(out, n, " the game's take (action %d) called; *** DROP SKIPPED - the inventory snapshot was incomplete or unreadable "
                  "(%s); pickup not verified ***", action, snapB ? "after" : "before");
        return;
    }
    if (want == lh::kNoId) {
        sprintf_s(out, n, " the game's take (action %d) called; *** DROP SKIPPED - the item's identity (ItemID, desc object +%zu) did not "
                  "read *** - taken as a normal pickup", action, kind == lh::ItemKind::Spawner ? kSpawnerDescObjOff : kChestDescObjOff);
        return;
    }
    int count = 0;
    const int idx = lh::UniqueInvDeltaMatch(s_before.p, s_before.count, s_before.n, s_after.p, s_after.count, s_after.id, s_after.n,
                                            want, &count);
    if (idx == -2) {
        sprintf_s(out, n, " the game's take (action %d) called; *** DROP SKIPPED - multiple changed entries have ItemID %d; "
                  "pickup not verified ***", action, want);
        return;
    }
    if (idx < 0) {
        sprintf_s(out, n, " the game's take (action %d) called; DROP SKIPPED - no entry of ItemID %d was added or raised (%d -> %d entries: "
                  "ammo / cash / a collectable is taken with no entry) - taken as a normal pickup", action, want, s_before.n, s_after.n);
        return;
    }
    void* entry = s_after.p[idx];
    if (!g_dropItem) {
        sprintf_s(out, n, " the game's take (action %d) called; entry %p +%d; *** DROP OFF - DropItem's code does not match (see WORLD "
                  "ITEMS at READY) - the item is in the inventory ***", action, entry, count);
        return;
    }
    void* dropped = SafeDropItem(g_player, entry, count);
    if (!dropped) {
        sprintf_s(out, n, " the game's take (action %d) called; entry %p +%d; *** DROP FAILED - DropItem returned null / faulted - the item "
                  "is in the inventory ***", action, entry, count);
        return;
    }
    const bool moved = Wd && SafeSetXform(dropped, Wd);
    float back[12] = {};
    const bool readBack = moved && SafeGetXform(dropped, back);
    const float dx = readBack ? back[3] - Wd[3] : 0.0f, dy = readBack ? back[7] - Wd[7] : 0.0f, dz = readBack ? back[11] - Wd[11] : 0.0f;
    float was = -1.0f;
    const bool zeroed = SafeZeroDropSpeed(dropped, &was);
    sprintf_s(out, n, " the game's take (action %d) called; entry %p of ItemID %d (the carried item's %d) +%d (%d -> %d entries); the "
              "game's drop (+B9EEF0) -> new dropped item %p; %s; read back %s %.4f m; flight speed [+1412] %.2f -> %s", action, entry,
              s_after.id[idx], want, count, s_before.n, s_after.n, dropped,
              moved ? "moved to the drawn item matrix" : Wd ? "*** SetWorldXform MISSING / FAULTED - left where the game dropped it ***"
                                                           : "*** no drawn hand pose - left where the game dropped it ***",
              readBack ? "off by" : "(not read)", readBack ? sqrtf(dx * dx + dy * dy + dz * dz) : 0.0f, was,
              zeroed ? "0 (it falls)" : "*** NOT zeroed (faulted) ***");
}

struct PickupSelection {
    uintptr_t hand[2] = {};
    uintptr_t fists = 0;
    uintptr_t rows = 0;
    int rowCount = -1;
    int slot = -1;
    bool ok = false;
};

PickupSelection ReadPickupSelection(uintptr_t player)
{
    PickupSelection s;
    uintptr_t ref[2] = {};
    s.ok = ReadPtr(player + 5808, &ref[0]) && ReadPtr(player + 5840, &ref[1]) &&
           (!ref[0] || ReadPtr(player + 5816, &s.hand[0])) && (!ref[1] || ReadPtr(player + 5848, &s.hand[1])) &&
           ReadPtr(player + 10672, &s.fists) && ReadPtr(player + 10648, &s.rows) &&
           ReadI32(player + 10656, &s.rowCount) && ReadI32(player + 10832, &s.slot);
    return s;
}

void LogVestStacks(const char* phase, const InvSnap& snap, bool complete, int id)
{
    if (!complete || id == lh::kNoId) {
        LOG("lidhand: [VEST-ITEM] %s inventory unavailable (snapshot %s, item ID %s)", phase,
            complete ? "ok" : "FAILED", id == lh::kNoId ? "unreadable" : "read");
        return;
    }
    int entries = 0;
    long long total = 0;
    for (int i = 0; i < snap.n; ++i) {
        if (snap.id[i] != id) { continue; }
        ++entries;
        total += snap.count[i];
        if (entries <= 8) {
            LOG("lidhand: [VEST-ITEM] %s ID %d stack %d entry %p count %d", phase, id, entries, snap.p[i], snap.count[i]);
        }
    }
    LOG("lidhand: [VEST-ITEM] %s ID %d: %d matching stack(s), total %lld%s", phase, id, entries, total,
        entries > 8 ? " (first 8 listed)" : "");
}

struct VestStackDetails {
    void* entry = nullptr;
    int type = -1;
    unsigned modifierCount = 0;
    unsigned modifiers[8] = {};
    bool readable = false;
};

bool ReadVestStackDetails(void* entry, VestStackDetails& details)
{
    __try {
        void* desc = static_cast<char*>(entry) + kInvDescObjOff;
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(desc);
        if (!vt) { return false; }
        using TypeFn = int(__fastcall*)(void*);
        using CountFn = unsigned(__fastcall*)(void*);
        using ModifierFn = unsigned(__fastcall*)(void*, unsigned);
        const auto typeFn = *reinterpret_cast<const TypeFn*>(vt + 0x1c0);
        const auto countFn = *reinterpret_cast<const CountFn*>(vt + 0xd18);
        const auto modifierFn = *reinterpret_cast<const ModifierFn*>(vt + 0xd20);
        if (!typeFn || !countFn || !modifierFn) { return false; }
        details.entry = entry;
        details.type = typeFn(desc);
        details.modifierCount = countFn(desc);
        if (details.modifierCount > 128) { return false; }
        const unsigned n = details.modifierCount < 8 ? details.modifierCount : 8;
        for (unsigned i = 0; i < n; ++i) { details.modifiers[i] = modifierFn(desc, i); }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int CaptureVestStackDetails(const InvSnap& snap, bool complete, int id, VestStackDetails out[8])
{
    if (!complete || id == lh::kNoId) { return 0; }
    int n = 0;
    for (int i = 0; i < snap.n && n < 8; ++i) {
        if (snap.id[i] != id) { continue; }
        out[n].entry = snap.p[i];
        out[n].readable = ReadVestStackDetails(snap.p[i], out[n]);
        ++n;
    }
    return n;
}

void LogVestStackDetails(const char* phase, const VestStackDetails* details, int n)
{
    for (int i = 0; i < n; ++i) {
        const VestStackDetails& d = details[i];
        if (!d.readable) {
            LOG("lidhand: [VEST-STACK] %s entry %p descriptor details UNAVAILABLE", phase, d.entry);
            continue;
        }
        LOG("lidhand: [VEST-STACK] %s entry %p type %d modifier count %u%s",
            phase, d.entry, d.type, d.modifierCount, d.modifierCount > 8 ? " (first 8 shown)" : "");
        const unsigned count = d.modifierCount < 8 ? d.modifierCount : 8;
        for (unsigned j = 0; j < count; ++j) {
            LOG("lidhand: [VEST-STACK] %s entry %p modifier %u = %u", phase, d.entry, j, d.modifiers[j]);
        }
    }
}

// The item's descriptor object by verified class (0 = not a verified class): the same offsets StowItem's probe reads the ID through.
size_t DescOffOf(void* item, lh::ItemKind kind)
{
    if (kind == lh::ItemKind::Chest && IsVt(item, g_vtItem)) { return kChestDescObjOff; }
    if (kind == lh::ItemKind::Spawner && (IsVt(item, g_vtSpawner) || IsVt(item, g_vtSpawnerR) || IsVt(item, g_vtSpawnerC))) {
        return kSpawnerDescObjOff;
    }
    if (kind == lh::ItemKind::Dropped && IsVt(item, g_vtDropped)) { return 0x468; }
    return 0;
}

// The descriptor's ItemType (vtable +0x1C0, the slot fistswap / boneblend read on an inventory item's desc). -1 = unreadable.
int SafeDescType(void* descObj)
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(descObj);
        return (*reinterpret_cast<int(__fastcall* const*)(void*)>(vt + 0x1C0))(descObj);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// A weapon the hand can wield: melee 11..17 or a gun (the akimbo gun mask). *typeOut = the type read (-1 = not a verified class).
bool IsWieldable(void* item, lh::ItemKind kind, int* typeOut)
{
    *typeOut = -1;
    const size_t off = item ? DescOffOf(item, kind) : 0;
    if (!off) { return false; }
    const int t = SafeDescType(static_cast<char*>(item) + off);
    *typeOut = t;
    const unsigned long long gunMask = 0x2501FC0000ull;
    return (t >= 11 && t <= 17) || (t >= 0 && t <= 37 && ((gunMask >> t) & 1ull));
}

bool StowItem(void* player, void* item, lh::ItemKind kind, int vestZone, uintptr_t* takenEntry = nullptr, int side = 0)
{
    if (takenEntry) { *takenEntry = 0; }
    if (!DiagPickupEquip && !VestStowProbe && !takenEntry && vestZone < 0) {
        return SafeExecute(player, item);
    }
    const size_t descOff = DescOffOf(item, kind);
    if (!descOff) {
        LOG("lidhand: [PICKUP-EQUIP] diagnostic skipped: this item's class is not verified");
        return SafeExecute(player, item);
    }
    if (!ClimbNativeBuildSupported()) {
        LOG("lidhand: [PICKUP-EQUIP] diagnostic skipped: the exact supported game build was not verified");
        return SafeExecute(player, item);
    }

    // DroppedItem's descriptor is embedded at +0x468 in the verified Steam build's pickup gate (+0x6E2430).
    const int id = SafeItemId(static_cast<char*>(item) + descOff);
    char mesh[128] = {};
    const bool meshOk = vestZone >= 0 && g_getMeshName && SafeMeshName(item, mesh, sizeof(mesh));
    static InvSnap before, after;
    const bool beforeOk = InvSnapshot(before);
    const PickupSelection selBefore = ReadPickupSelection(reinterpret_cast<uintptr_t>(player));
    VestStackDetails detailsBefore[8] = {}, detailsAfter[8] = {};
    const int nBefore = vestZone >= 0 ? CaptureVestStackDetails(before, beforeOk && before.n < kMaxInv, id, detailsBefore) : 0;
    bool called = false;
    if (takenEntry) {   // BP1: into the hand - a full backpack is no reason to refuse it
        PackByHand byHand;
        called = SafeExecute(player, item);
    } else {
        called = SafeExecute(player, item);
    }
    const bool afterOk = InvSnapshot(after);
    const PickupSelection selAfter = ReadPickupSelection(reinterpret_cast<uintptr_t>(player));
    const int nAfter = vestZone >= 0 ? CaptureVestStackDetails(after, afterOk && after.n < kMaxInv, id, detailsAfter) : 0;

    int delta = 0;
    const bool complete = beforeOk && afterOk && before.n < kMaxInv && after.n < kMaxInv;
    const int match = complete
        ? lh::UniqueInvDeltaMatch(before.p, before.count, before.n, after.p, after.count, after.id, after.n, id, &delta) : -1;
    if (vestZone >= 0) {
        LOG("lidhand: [VEST-ITEM] zone %d, kind %s, ID %d, model %s; ID and model are not proven unique variants",
            vestZone, KindName(kind), id, meshOk ? mesh : "UNAVAILABLE");
        LogVestStacks("before", before, beforeOk && before.n < kMaxInv, id);
        LogVestStacks("after", after, afterOk && after.n < kMaxInv, id);
        LogVestStackDetails("before", detailsBefore, nBefore);
        LogVestStackDetails("after", detailsAfter, nAfter);
    }
    LOG("lidhand: [PICKUP-EQUIP] %s item %p: item ID %d (unread=%d; ID is not a unique instance) | take %s | "
        "inventory snapshots %s %d -> %s %d entries (cap %d; last step: %s; tolerated null %d, no-count %d, no-ID %d) | candidate %s %p +%d",
        KindName(kind), item, id, lh::kNoId, called ? "called (not proof of acceptance)" : "FAULTED",
        beforeOk ? "ok" : "FAILED", before.n, afterOk ? "ok" : "FAILED", after.n, kMaxInv, g_invSnapFail,
        after.skippedNull, after.skippedCount, after.noId,
        !complete ? "UNAVAILABLE (snapshot failed or reached cap)" : match == -2 ? "AMBIGUOUS" : match < 0 ? "NONE" : "one (not verified)",
        match >= 0 ? after.p[match] : nullptr, delta);
    if (takenEntry && match >= 0) { *takenEntry = reinterpret_cast<uintptr_t>(after.p[match]); }
    if (vestZone >= 0 && called && VestEnable) { VestOnStowed(side, vestZone, id, meshOk ? mesh : nullptr); }
    LOG("lidhand: [PICKUP-EQUIP] selection before %s: right %p left %p fists %p slot %d | after %s: right %p left %p fists %p slot %d",
        selBefore.ok ? "ok" : "FAILED", reinterpret_cast<void*>(selBefore.hand[0]), reinterpret_cast<void*>(selBefore.hand[1]),
        reinterpret_cast<void*>(selBefore.fists), selBefore.slot, selAfter.ok ? "ok" : "FAILED",
        reinterpret_cast<void*>(selAfter.hand[0]), reinterpret_cast<void*>(selAfter.hand[1]), reinterpret_cast<void*>(selAfter.fists),
        selAfter.slot);
    if (match >= 0 && selAfter.ok && selAfter.rowCount >= 0 && selAfter.rowCount <= 32 &&
        (selAfter.rowCount == 0 || selAfter.rows)) {
        const uintptr_t entry = reinterpret_cast<uintptr_t>(after.p[match]);
        bool readable = true;
        int matches = 0;
        for (int i = 0; i < selAfter.rowCount; ++i) {
            uintptr_t right = 0, left = 0;
            const uintptr_t row = selAfter.rows + static_cast<uintptr_t>(i) * 24;
            if (!ReadPtr(row, &right) || !ReadPtr(row + 8, &left)) { readable = false; break; }
            if (right == entry || left == entry) {
                ++matches;
                LOG("lidhand: [PICKUP-EQUIP] matching inventory entry is in quick slot %d (right %d left %d)",
                    i, right == entry ? 1 : 0, left == entry ? 1 : 0);
            }
        }
        LOG("lidhand: [PICKUP-EQUIP] quick-slot scan %s; %d matching row(s); selected slot %d",
            readable ? "complete" : "FAILED", matches, selAfter.slot);
    } else {
        LOG("lidhand: [PICKUP-EQUIP] quick-slot scan skipped: no matching entry or quick-slot state unavailable");
    }
    return called;
}

// The ms since `side`'s catch (-1 = not a caught carry) - for the DRAWN line (fix list F3a's measure). COST: one QPC read, an event.
double PromoteAgeMs(int side)
{
    const LONGLONG c = g_hand[side].caughtQpc;
    if (!g_hand[side].caught || !c) { return -1.0; }
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return QpcMs(q.QuadPart) - QpcMs(c);
}

// THE GRIP THROW's CATCH (plan 2026-12-11 Task 7, trace 20261211_1500): a caught weapon, already detached by ReleaseItem in WH1's stow
// order, into the RIGHT hand: the game's take, the one inventory entry it added (a snapshot diff), that entry's quick-slot row, the
// game's select of the row (+BD6F60). Every outcome is named. An event - never per frame. Game thread.
void PromoteTake(int side, void* item, bool pass, const char* tail)
{
    static InvSnap s_b, s_a;   // ~8 KB each - static (game thread only), as TakeAndDrop's
    const bool snapB = InvSnapshot(s_b);
    bool took = false;
    { PackByHand byHand; took = SafeExecute(g_player, item); }   // BP1: a catch is a take by hand too
    const bool snapA = InvSnapshot(s_a);
    void* added = nullptr;
    int nNew = 0;
    if (snapB && snapA) {
        for (int i = 0; i < s_a.n; ++i) {
            bool old = false;
            for (int j = 0; j < s_b.n && !old; ++j) { old = s_a.p[i] == s_b.p[j]; }
            if (!old) {
                ++nNew;
                added = s_a.p[i];
            }
        }
    }
    // F5a (trace 20261211_1656): a caught GUN of ours - its loaded rounds back, right after the take returned (the take's unload and the
    // game's auto-fill of an empty gun both ran inside it, G3) and before the select. Only the exact DroppedItem our throw returned.
    if (g_gunRec.obj && g_gunRec.obj == item) {
        int total = -1, before = -1, want = -1, after = -1;
        const int rc = (nNew == 1 && added) ? SafeGunRestore(g_player, added, g_gunRec.saved, &total, &before, &want, &after) : -2;
        if (rc != 1) {   // 1.2 (trace 20261213_2130): only a NOT RESTORED is named - the RESTORED line cut
            LARGE_INTEGER gq;
            QueryPerformanceCounter(&gq);
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] GUN ROUNDS #%ld %s - the %s hand's caught gun (DroppedItem %p, type %d) -> InventoryItem %p | saved at "
                "the throw %d | clip after the take %d (the game's unload / auto-fill) | pouch total %d | written min(saved, pouch) %d | read "
                "back %d | %.0f ms after the throw",
                g_gunRec.n, rc == 0 ? "*** NOT RESTORED - no ammo id / a call not resolved ***"
                : rc == -1 ? "*** NOT RESTORED - FAULTED ***" : "*** NOT RESTORED - the take added no single new entry ***",
                kSideName[side], item, g_gunRec.type, added, g_gunRec.saved, before, total, want, after, QpcMs(gq.QuadPart) - g_gunRec.tMs);
        }
        g_gunRec = GunRec{};
    }
    unsigned rows = 0;
    const int slot = nNew == 1 ? SafeFindSlot(g_player, added, &rows) : -3;
    const int sel = slot >= 0 ? SafeSelectSlot(g_player, slot) : -3;
    // Fix list F3b (trace 20261211_1420): the game's own immediate hand update right after its select returned 1 - the WeaponVis is made
    // at the visual's next update, not after UpdateItem's 0.2 s count-down (RUN GT2: 194 ms of empty hand). Hand 0 only.
    const int upd = sel == 1 ? SafeUpdateItemNow(g_player) : -3;
    const char* updText = upd == 1 ? "called" : upd == 0 ? "*** OFF (its code did not match) - the game's 0.2 s count-down ***"
                        : upd == -1 ? "*** FAULTED ***" : "not called (not selected)";
    const int t0 = SafeHand0Type(g_player);
    char slotText[160];
    if (slot >= 0) {
        sprintf_s(slotText, "row %d of %u", slot, rows);
    } else if (slot == -1) {
        sprintf_s(slotText, "*** NOT IN A SLOT (%u rows) - the weapon is in the inventory (the game's own pickup), not drawn ***", rows);
    } else if (slot == -2) {
        sprintf_s(slotText, "*** the rows did not read (count %u) ***", rows);
    } else {
        strcpy_s(slotText, "not looked up (the take added no single new entry)");
    }
    const char* selText = sel == 1 ? "returned 1 (selected)" : sel == 0 ? "*** returned 0 - the game refused (its own gates) ***"
                        : sel == -1 ? "*** OFF (its code did not match) ***" : sel == -2 ? "*** FAULTED ***" : "not called";
    // 1.2 (trace 20261213_2130): named only when something in the draw failed - a clean DRAWN line is cut
    if (sel != 1 || upd != 1 || !took || !(snapB && snapA)) {
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
        LOG("lidhand: [GRIPTHROW] %s%s - the %s hand's caught weapon %p | the game's take (+B9B930) %s | inventory %s: %d new entr%s %p | "
            "quick slot %s | select +BD6F60 %s | UpdateItem(hand 0, immediate) +BAEEC0 %s | hand 0 now type %d (10 = fists, -2 = none) | "
            "%.0f ms after the catch%s",
            sel == 1 ? "DRAWN" : "NOT DRAWN", pass ? " (PASS from the left hand)" : "", kSideName[side], item,
            took ? "called" : "*** FAULTED ***", (snapB && snapA) ? "read" : "*** NOT READ ***", nNew, nNew == 1 ? "y" : "ies", added,
            slotText, selText, updText, t0, PromoteAgeMs(side), tail);
    }
    if (sel == 1) {
        InterlockedIncrement(&g_nDrawn);
        // the take's buzz (no new key) - on the hand that caught it (step 2: a left catch is drawn in the left hand)
        const bool leftWield = side == 1 && !pass;
        if (RigTwoHandHaptic > 0.0f) { PulseController(leftWield ? kLeftHand : kRightHand, RigTwoHandHaptic, 40); }
        // RUN F5B1 fix (trace 20261211_2000): a RIGHT draw ends any armed left wield - at 19:06:08 the take handed the right catch the
        // SAME InventoryItem pointer as the thrown left gun, and the still-armed wield drew it LEFT.
        if (!leftWield) { WieldLeftEnd(pass ? "the right hand took the weapon from the left (a pass)" : "a RIGHT catch's take"); }
        // left-handed mode fix round 2 (trace 20261213_1904; Jay: the right catch moving to the left hand "needs to be fixed"): in Left mode
        // the weapon the RIGHT hand caught stays right until another item is drawn. Right mode: nothing. COST: one compare.
        if (!leftWield && added) { DominantStayRight(added); }
        // STEP 2 W1 / W6 (trace 20261211_1530; Jay: "A left catch wields it straight away"): a LEFT catch's weapon is drawn in the LEFT
        // hand when hand 0's type is a one-handed melee (12 Knife / 13 Stick, INV-644); anything else stays drawn in the right, named.
        if (leftWield) {
            const bool oneHanded = t0 == 12 || t0 == 13;
            // F5b stage 1 (trace 20261211_1900): a firearm too - the game's own firearm mask, the crossbow (37) out (Jay: bows "require alot
            // of work"). Its left hold is the live mirror of the right one; its fingers the family's ready hold mirrored (Jay "A").
            const bool gun = t0 >= 0 && t0 < 64 && ((kFirearmMask >> t0) & 1ULL) != 0 && t0 != kCrossbowType;
            const bool arm = (oneHanded || gun) && added;
            if (arm) {
                WieldLeftArm(added, gun);   // (its ARMED line cut for 1.2, trace 20261213_2130)
            } else {
                // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
                LOG("lidhand: [GRIPTHROW] LEFT WIELD REFUSED - InventoryItem %p, hand 0 type %d%s", added, t0,
                    !added ? " - *** no single added entry *** - drawn in the RIGHT hand"
                    : " - not a one-handed melee (12 Knife / 13 Stick) nor a firearm: drawn in the RIGHT hand (two-handed melee / bows stay "
                      "right)");
            }
        }
    }
}

// The grip opened (or the item was lost) while carrying: stow or give back (spec §4.5).
// explodedLive (final review finding 3): a held carriable that exploded but is still live - let go where it is, physics on, nothing else.
// promote (plan 2026-12-11 Task 7): a caught weapon goes to the right hand - WH1's stow order (category / locals back, detached), then
// PromoteTake instead of the stow's plain take. pass = it was carried by the LEFT hand (the right hand took it from there).
// equip (pickup_equip): a grabbed weapon - taken into the inventory and into this hand.
// use (vest.cpp, Jay 2026-12-11 "pick it up for immediate use"): a loose item brought to the mouth / triggered - taken into the inventory
// here (the satchel's take), its entry handed to VestOnCarriedTaken for the game's use.
void ReleaseItem(int side, bool lost, bool explodedLive = false, bool promote = false, bool pass = false, bool equip = false, bool use = false)
{
    HandState& H = g_hand[side];
    if (!H.item) { return; }
    H.gloveFly = false;   // a glove pull let go mid-flight (trace 20261221_1420): today's let-go below, no more blend
    void* item = H.item;
    if (lost) {
        HandCarryForget(H.carry, "lidhand: the container left the opened state");
        InterlockedIncrement(&g_nForgot);
        // The item may already be destroyed (§13.5): no call on it - its category is left as it is (trace 20261120_1634).
        const bool owedCat = H.catSet;
        H.catSet = false;
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FORGOT %s hand's %s item %p - %s%s", kSideName[side], KindName(H.kind), item,
            H.kind == lh::ItemKind::Chest ? "its container left state 1 (the game removes its placed items, §13.5)"
                                          : "the engine no longer returns it by its id, or it left the hand's holder (destroyed / "
                                            "taken by the game) - no call on it (INV-663)",
            owedCat ? " | collision category left at 2048 (the item is gone or the game's - not touched)" : "");
    } else {
        // Where the player SEES the item now (the drawn socket x its grip row - the root elements are drawn there): a dropped item is
        // released there (trace 20261120_2210). Read BEFORE anything is restored.
        float D0[12], Wd[12];
        const bool haveWd = RigDrawnHolderRead(side, D0);
        if (haveWd) { Mul34(D0, H.rel, Wd); }
        int action = -1;
        // only where the release reads it (review minor 5): OnItemRelease returns Drop for a Carriable without it
        const bool haveAction = lh::ReleaseNeedsAction(H.kind) && SafeAction(item, g_player, &action);
        // The SATCHEL (Jay 2026-12-11) replaces the over-shoulder take: the lower back, either hand. satchel_enable=0 = the shoulder.
        // physics fork test 2: anywhere near the vest / belt counts too (crafting parts let go 0.09 - 0.22 m from a belt slot fell)
        const bool nearBody = !equip && !use && !promote && VestNearBody(side, 0.0f);
        const bool inShoulder = (SatchelEnable ? HolsterInSatchel(side) : InShoulder(side)) || nearBody;
        float vestLocal[3] = {};
        bool vestTracked = false;
        const int vestZone = (equip || use || promote) ? -1 : VestEnable ? VestFreeZoneOf(side) : VestStowProbe ? VestStowZone(side, vestLocal, vestTracked) : -1;
        // A grabbed weapon (pickup_equip): straight into the inventory and into this hand - the take below, then FistSwapEquip.
        const lh::ItemRelease what = (equip || use || promote) ? lh::ItemRelease::Stow
                                           : lh::OnVestStowRelease(inShoulder, (vestZone == 4 && VestCarriedIsMedkit(side)) ? 0 : vestZone,
                                                                   haveAction ? action : -1, H.kind);   // test vest-21: a medkit at the pouch
        if (VestEnable) {
            float vl[3];
            float vd = -1.0f;
            const int vn = VestZoneDebug(side, vl, &vd);
            LOG("lidhand: [VEST] %s hand let go of a carried item: hand at %.3f %.3f %.3f (chest frame), nearest vest slot %d at %.3f m "
                "(reach %.2f) -> %s", kSideName[side], vl[0], vl[1], vl[2], vn, vd, VestRadius,
                vestZone >= 0 ? "onto that EMPTY slot" : nearBody ? "near the body: INTO THE INVENTORY"
                              : vn >= 0 && vd <= VestRadius ? "that slot is FULL" : "not on the vest");
        } else if (VestStowProbe) {
            LOG("lidhand: [VEST-STOW-PROBE] %s hand release: zone %d (-1 miss), tracking %s, local %.3f %.3f %.3f m, action %d, kind %s, "
                "result %s; stow goes to ordinary inventory, not a retained slot",
                kSideName[side], vestZone, vestTracked ? "ok" : "UNAVAILABLE", vestLocal[0], vestLocal[1], vestLocal[2], action, KindName(H.kind),
                what == lh::ItemRelease::Stow ? "stow" : what == lh::ItemRelease::Drop ? "drop" : "give back");
        }
        // The item's own category back BEFORE it returns to its hook and before the game's take (trace 20261120_1634).
        char catText[192] = "";   // + the root-element restore text (trace 20261120_2113) - 96 could overflow strcat_s
        if (H.catSet) {
            const bool restored = SafeSetCategory(item, H.savedCat);
            sprintf_s(catText, " | collision category %s %d", restored ? "restored" : "*** RESTORE FAULTED *** (left 2048, wanted",
                      H.savedCat);
            if (!restored) { strcat_s(catText, ")"); }
            H.catSet = false;
        }
        // The item's root elements back to their locals latched at the take, BEFORE the give-back (trace 20261120_2113; RUN LP1: the
        // per-tick world writes leave the engine's rebuilt locals hand-relative, so the item floated where it was let go).
        int nRestored = 0;
        for (int k = 0; k < H.placeN; ++k) {
            if (SafeSetLocal(item, H.placeElem[k], H.placeLocal[k])) { ++nRestored; }
        }
        char localText[96] = "";
        if (H.placeN > 0) {
            sprintf_s(localText, " | %d of %d root element local(s) restored%s", nRestored, H.placeN,
                      nRestored == H.placeN ? "" : " *** a local write FAULTED ***");
        }
        strcat_s(catText, localText);
        // HOME FIRST (trace 20261120_2210): a chest item back on its hook (LP2's give-back); a placed item back to its world matrix (its
        // "taken" record is keyed by its world position - INV-758); a dropped item detached where it is shown (its OnDetached restarts
        // its physics; stowed, it is detached where it is and the take destroys it).
        bool back = false, detached = false;
        if (H.kind == lh::ItemKind::Chest) {
            back = HandCarryGiveBack(H.carry, "lidhand: release");
        } else if (H.kind == lh::ItemKind::Spawner) {
            back = HandCarryReleaseWorld(H.carry, H.carry.homeWorld, "lidhand: home");
        } else {
            back = HandCarryReleaseWorld(H.carry, (what == lh::ItemRelease::Drop && haveWd) ? Wd : nullptr, "lidhand: drop", &detached);
        }
        // FREE of the hand once the detach returned, even when the placement write after it faulted (review minor 8): a carriable then
        // still gets its physics back (it would otherwise hang in the air), a DroppedItem its drop line.
        const bool freed = lh::ReleaseFreed(back, detached);
        const char* detachText = back ? "ok" : freed ? "ok, but its placement write FAULTED (left where the holder had it)"
                                                     : "*** FAULTED twice - the object stays on the holder, the carry is forgotten ***";
        if (H.kind == lh::ItemKind::Carriable && explodedLive) {
            // EXPLODED IN THE HAND (final review finding 3): detached above where it is shown; physics back on so it is not left floating;
            // no credit, no player ignore, no velocity (it was not thrown).
            const bool physOn = freed && SafePhysicsOn(item);
            // [PROBE: CARRYHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [CARRYHAND] EXPLODED IN HAND %s hand's carriable %p (its +1008 set, still live by id) - let go: detach %s | "
                "physics ON %s | no credit / velocity%s", kSideName[side], item, detachText, physOn ? "ok" : "*** NOT ON ***", catText);
        } else if (H.kind == lh::ItemKind::Carriable) {
            // THE THROW (trace 20261126_1500; Jay: "a physical throw by arm movement & releasing grip"): already detached at the drawn item
            // matrix above. Then: physics ON (ours - these classes' detach restarts nothing), the game's own throw writes (credit by exact
            // class, the player's 1 s ignore), the hand's velocity (1:1, capped) through ObjectDI +432, read back through +440.
            throwable::Vec3 hv{};
            double atMs = 0.0;
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            const bool haveV = H.hist.Fastest(QpcMs(now.QuadPart), kCarryVelWindowMs, hv, atMs);
            const lh::V3 v = haveV ? lh::CarryLaunchVelocity(lh::V3{ hv.x, hv.y, hv.z }, lh::kCarryMaxSpeed) : lh::V3{};
            const float hs = std::sqrt(hv.x * hv.x + hv.y * hv.y + hv.z * hv.z);
            const float vs = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
            const bool physOn = freed && SafePhysicsOn(item);
            int credit = 0;
            const lh::CreditResult cred = freed ? SafeCredit(item, g_player, &credit) : lh::CreditResult::NotCalled;
            const bool ignOk = freed && SafeIgnorePlayer(g_player, item);
            const float vw[3] = { v.x, v.y, v.z };
            const bool velOk = freed && physOn && SafeSetLinVel(item, vw);
            float rb[3] = { 0.0f, 0.0f, 0.0f };
            const bool rbOk = velOk && SafeGetLinVel(item, rb);
            InterlockedIncrement(&g_nThrow);
            InterlockedIncrement(&g_nDrop);
            // [PROBE: CARRYHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [CARRYHAND] THROW %s hand's carriable %p: detach %s | hand %s %.2f m/s (age %.0f ms) -> velocity (%.2f %.2f %.2f) "
                "%.2f m/s%s | physics ON %s | credit %s | player ignore 1 s %s | velocity %s, read back (%.2f %.2f %.2f) %s%s",
                kSideName[side], item, back ? (haveWd ? "at the drawn item matrix" : "*** at the holder (no drawn pose) ***") : detachText,
                haveV ? "speed" : "*** NO VELOCITY (fewer than 2 samples >= 30 ms apart) - dropped ***", hs,
                haveV ? (QpcMs(now.QuadPart) - atMs) : -1.0, v.x, v.y, v.z, vs, vs + 1e-4f < hs ? " (CAPPED)" : "",
                physOn ? "ok" : "*** NOT ON ***",
                lh::CreditText(cred, credit),
                ignOk ? "ok" : "*** NOT set ***", velOk ? "set (+432)" : "*** NOT SET ***", rb[0], rb[1], rb[2],
                rbOk ? "(+440)" : "*** NOT READ ***", catText);
        } else if (promote && back) {
            PromoteTake(side, item, pass, catText);
        } else if (what == lh::ItemRelease::Stow && back) {
            uintptr_t entry = 0;
            const bool ok = StowItem(g_player, item, H.kind, vestZone, (equip || use) ? &entry : nullptr, side);
            InterlockedIncrement(&g_nStow);
            if (use) { VestOnCarriedTaken(side, ok ? entry : 0); }
            if (equip) {
                if (ok && entry) {
                    FistSwapEquip(reinterpret_cast<uintptr_t>(g_player), side, entry, "physical pickup");
                } else {
                    LOG("lidhand: [PICKUP-EQUIP] *** EQUIP %s hand NOT DONE: take %s, %s ***", kSideName[side], ok ? "called" : "FAULTED",
                        entry ? "its entry was found" : "nothing new in the inventory: the game REFUSED the weapon, it lies where it was let go");
                }
            }
            // THE STOW BUZZ (trace 20261124_1910, Jay: "Need haptic response for item stowing"): the take's pulse on the stowing hand,
            // only once the game's take returned ok. rig_two_hand_haptic scales it with the other lidhand pulses (no new key).
            const char* pulseText = "no pulse (the take faulted)";
            if (ok) {
                if (!(RigTwoHandHaptic > 0.0f)) {
                    pulseText = "no pulse (rig_two_hand_haptic 0)";
                } else {
                    pulseText = PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic, 40)
                        ? "pulse queued" : "pulse REFUSED (PulseController false)";
                }
            }
            // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [LIDHAND] STOW %s hand's %s item %p at %s - the game's own take (+B9B930, action %d) %s | %s%s",
                kSideName[side], KindName(H.kind), item, equip ? "the grab (pickup equip)" : use ? "the vest's use (mouth / trigger)" : vestZone >= 0 ? "vest test zone"
                                                          : SatchelEnable ? "the satchel" : "shoulder", action,
                ok ? "called" : "*** FAULTED ***", pulseText, catText);
        } else if (what == lh::ItemRelease::Drop && freed && H.kind == lh::ItemKind::Dropped) {
            float was = -1.0f;
            const bool zeroed = SafeZeroDropSpeed(item, &was);
            InterlockedIncrement(&g_nDrop);
            // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [LIDHAND] DROP dropped %s hand's item %p - detached at the hand (%s); its own OnDetached restarts its "
                "physics | flight speed [+1412] %.2f -> %s%s", kSideName[side], item,
                !back ? detachText : haveWd ? "at the drawn item matrix" : "*** no drawn hand pose - left at the holder ***", was,
                zeroed ? "0 (it falls)" : "*** NOT zeroed (faulted) ***", catText);
        } else if (what == lh::ItemRelease::Drop && back) {
            char dropText[512];   // 320 -> 512 (trace 20261121_1627): the success line names two ItemIDs now (~340 chars at most)
            TakeAndDrop(item, H.kind, haveWd ? Wd : nullptr, action, dropText, sizeof(dropText));
            InterlockedIncrement(&g_nDrop);
            // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [LIDHAND] DROP %s %s hand's item %p (put home first) -%s%s", KindName(H.kind), kSideName[side], item, dropText,
                catText);
        } else {
            InterlockedIncrement(&g_nGiveBack);
            // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
            LOG("lidhand: [LIDHAND] GIVE BACK %s hand's %s item %p to its place (%s; action %d%s)%s%s", kSideName[side], KindName(H.kind),
                item, inShoulder ? "in the stow zone" : "away from the stow zone", action,
                action == 23 ? " = the inventory refuses it" : action < 0 ? " = not read" : "", back ? "" : " *** give-back failed ***",
                catText);
        }
    }
    H.kind = lh::ItemKind::Chest;
    H.physOff = false;
    H.item = nullptr;
    H.itemOwner = nullptr;
    H.placeN = 0;   // the drawn-hand placement stops with the carry; the engine composes the item from its hook again
    // the grip's fingers stop BEFORE g_carried clears (trace 20261120_2057): a finger pass that reads -1 writes nothing for this side
    InterlockedExchange(&g_poseRow[side], -1);
    H.poseRow = -1;
    H.caught = false;   // the grip throw's catch (plan 2026-12-11 Task 7) ends with the carry
    H.promoteSaid = false;
    H.waitSaid = false;     // fix list F3a (trace 20261211_1420)
    H.backdated = -1.0f;
    g_carried[side] = nullptr;
}

// THE GRIP THROW's CATCH (plan 2026-12-11 Task 7, trace 20261211_1500). A caught weapon carried by `side` goes to the RIGHT hand once
// the game's own take accepts it: no other weapon drawn in hand 0 (spec §6.4: then the catch stays carried), the item's action and its
// CanExecute (+6E2430 refuses within 0.5 s of the stop - R13) say yes. pass = the right hand's press on the LEFT hand's caught weapon
// (an edge - a refusal is said and not retried). The catch's own promotion waits for the game's removal of the thrown weapon (fix list
// F3a, trace 20261211_1420 - it replaced the 600 ms wait) and retries each tick, said once.
// True = it was handed to ReleaseItem(promote). COST while waiting: one QPC read, one guarded hand read, two vcalls.
bool TryPromote(int side, bool pass)
{
    HandState& H = g_hand[side];
    if (!H.item || !H.caught) { return false; }
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    const double ageMs = QpcMs(q.QuadPart) - QpcMs(H.caughtQpc);
    // Fix list F3a (trace 20261211_1420): the 600 ms wait is gone (the stop's +1304 is back-dated past CanExecute's 0.5 s). The take
    // waits only while the game has not removed the thrown weapon yet (the hold ARMED) - never taken before that removal (fix list "Not
    // proposed": the added copy's quick slot while the original still holds it is not read).
    if (WeaponHoldArmed()) {
        if (pass) {   // 1.2 (trace 20261213_2130): the PASS REFUSED line only - DRAW WAITS cut
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] PASS REFUSED - the %s hand's caught weapon %p: the game has not removed the thrown weapon yet (the "
                "hold is armed) | %.0f ms after the catch - it stays in the left hand", kSideName[side], H.item, ageMs);
        }
        return false;
    }
    const int t0 = SafeHand0Type(g_player);
    const char* why = nullptr;
    int action = -1;
    bool can = false;
    if (t0 == -1) {
        why = "hand 0's selected item did not read";
    } else if (t0 >= 0 && t0 != kFistsType && (side == 0 || pass)) {
        // (step 2, trace 20261211_1530: a LEFT catch draws whatever hand 0 holds - Jay's A, the game's select puts that weapon away)
        why = "another weapon is drawn in the right hand (spec: the catch stays carried)";
    } else if (!SafeAction(H.item, g_player, &action) || !SafeCanExecute(H.item, g_player, action, &can)) {
        why = "the item's action / CanExecute did not read";
    } else if (!can) {
        why = "the game's own take refuses it now (CanExecute +6E2430 false)";
    }
    if (why) {
        if (pass || !H.promoteSaid) {
            H.promoteSaid = true;
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] %s - the %s hand's caught weapon %p: %s | hand 0 type %d | action %d | %.0f ms after the catch%s",
                pass ? "PASS REFUSED" : "STAYS CARRIED (retried each tick, said once)", kSideName[side], H.item, why, t0, action, ageMs,
                pass ? " - it stays in the left hand" : "");
        }
        return false;
    }
    ReleaseItem(side, false, false, true, pass);
    return true;
}

// THE GRIP THROW's CATCH (plan 2026-12-11 Task 7, trace 20261211_1500), once per tick BEFORE the per-hand loop: follows the item
// throwable.cpp handed over, decides with wcatch::Tracker (in the air only; a press edge, or a held grip, within loot_reach_m of the
// item's box; never a busy hand; the nearer hand) and on a Catch names the item the loop's take block takes for that hand THIS tick.
// COST: weapon_throw_grip=0 -> one bool test. On: two squeeze reads per tick (the grip edges must run every tick, so a press that
// began before an item was tracked is not an edge for it) + one shared SRW lock; while an item is tracked (in the air, <= 3 s): the
// instance check (3 export calls), one guarded byte, the session read (4 guarded reads), SafeBox, two HandWorldPos.
void CatchTick()
{
    g_catchTake[0] = g_catchTake[1] = nullptr;
    if (!WeaponThrowGrip) {
        g_catchGen = 0;
        g_catchIgn = false;   // F1: an ignore left set ends by the game's own expiry (<= 3 s)
        return;
    }
    // (the landing detour's install moved to LidHandTick - trace 20261221_1000: the landing take rides lid_by_hand, not this switch)
    const dlvr::wcatch::Params prm{ LootReachM, dlvr::wcatch::kMaxTrackMs };
    dlvr::wcatch::Input in{};
    for (int h = 0; h < 2; ++h) {   // the decision's order: 0 left, 1 right
        float sq = 0.0f;
        in.hand[h].gripOk = GetControllerSqueeze(h == 0 ? kLeftHand : kRightHand, sq);
        in.hand[h].grip = sq;
    }
    WeaponCatchItem it{};
    if (!WeaponCatchPeek(&it)) {
        in.tracked = false;
        g_catch.Update(in, prm);
        g_catchGen = 0;
        g_catchIgn = false;   // F1: only our own Done clears the hand-off, after its removal below
        return;
    }
    if (it.gen != g_catchGen) {
        // F1: a newer throw replaced an item whose ignore is still set - removed while the old item still reads alive by its id
        if (g_catchIgn) {
            int oldId = -1;
            bool oldDying = false;
            const bool alive = g_catchIdOk && ObjIdentity(g_catchIgnObj, &oldId, &oldDying) && !oldDying && oldId == g_catchId;
            const int rc = alive ? SafeUnignore(g_player, g_catchIgnObj) : -2;
            if (rc == 0 || rc == -1) {   // 1.2 (trace 20261213_2130): only the two failures - the plain REPLACED line cut
                // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
                LOG("lidhand: [GRIPTHROW] REPLACED - weapon %p by a newer throw | player ignore %s", g_catchIgnObj,
                    rc == 0 ? "*** NOT removed: +BACC10 OFF - the game's expiry ends it ***" : "*** removal FAULTED ***");
            }
            g_catchIgn = false;
        }
        g_catchGen = it.gen;
        bool dying0 = false;
        g_catchIdOk = ObjIdentity(it.obj, &g_catchId, &dying0) && !dying0;
        g_catch.Reset();
    }
    in.tMs = WeaponCatchNowMs();
    in.tracked = true;
    in.rope = it.rope;
    in.throwMs = it.trackMs;
    int idNow = -1;
    bool dying = false;
    const bool idRead = ObjIdentity(it.obj, &idNow, &dying);
    in.gone = !g_catchIdOk || !idRead || dying || idNow != g_catchId;
    unsigned char fl = 0;
    in.flyingOk = !in.gone && SafeReadByte(reinterpret_cast<uintptr_t>(it.obj) + kDropFlyingOff, &fl);
    in.flying = fl != 0;
    const int solo = PushGrabSessionSolo();
    in.solo = solo == 1;
    float box[6] = {};
    const bool boxOk = !in.gone && SafeBox(it.obj, box);
    for (int h = 0; h < 2; ++h) {
        const int side = h == 0 ? 1 : 0;   // lidhand: 0 = right, 1 = left
        float hw[3];
        const bool hOk = HandWorldPos(side, hw);
        in.hand[h].distOk = boxOk && hOk;
        in.hand[h].dist = in.hand[h].distOk ? looting::BoxDist(box, hw) : 0.0f;
        const HandState& H = g_hand[side];
        // busy: this hand already carries / owns a lid, holds a fuse / a switch handle / a body, or an earlier poller owns its press
        // (the climb, a holster, the two-handed hold, a reload - LidHandPoll's owners)
        in.hand[h].busy = H.item != nullptr || H.lid >= 0 || g_padOwned[side] != 0 || FuseHandHolding(side) || SwitchHandHolding(side) ||
                          BodyGrabHandActive(h) || (side == 1 && WeaponHandLeft());   // step 2: the left hand holds the weapon (W7)
    }
    const dlvr::wcatch::Step st = g_catch.Update(in, prm);
    using dlvr::wcatch::Ev;
    if (st.ev == Ev::None) { return; }
    if (st.ev == Ev::Tracked) {
        // F1 (trace 20261211_1420): the game's own player ignore over the whole catchable flight (DropItem's 0.7 s entry for the same key
        // gets the 3 s expiry) - the player's body cannot land it while it is catchable. Game thread (CLevel::Frame's serial post-update).
        g_catchIgn = !in.gone && SafeIgnoreFor(g_player, it.obj, kCatchIgnoreSec);
        g_catchIgnObj = it.obj;
        if (!g_catchIgn || !g_catchIdOk) {   // 1.2 (trace 20261213_2130): only an UNREAD id / an ignore NOT SET - the clean line cut
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] TRACKED #%u - the grip-thrown weapon %p (id %d%s) %.0f ms after the hand-off | flying %d | hands %.2f m "
                "(left) / %.2f m (right) from its box, reach %.2f | busy L %d R %d | player ignore %.1f s %s",
                it.gen, it.obj, g_catchId, g_catchIdOk ? "" : " *** UNREAD ***", st.flightMs, in.flying ? 1 : 0,
                in.hand[0].distOk ? in.hand[0].dist : -1.0f, in.hand[1].distOk ? in.hand[1].dist : -1.0f, LootReachM,
                in.hand[0].busy ? 1 : 0, in.hand[1].busy ? 1 : 0, kCatchIgnoreSec,
                g_catchIgn ? "SET (+BACA30)" : g_ignorePlayer ? "*** NOT SET (faulted / the item is gone) ***"
                                                             : "*** NOT SET - +BACA30 OFF (its code does not match) ***");
        }
        return;
    }
    // F1: the flight's decision is over - the ignore is removed now (before this tick's take, CatchTick runs before the per-hand loop),
    // while the item still reads alive by its id; a gone item's entry is left to the game's own expiry.
    char ignText[112] = "";
    if (g_catchIgn) {
        const int rc = (!in.gone && g_catchIdOk) ? SafeUnignore(g_player, it.obj) : -2;
        sprintf_s(ignText, " | player ignore %s", rc == 1 ? "removed (+BACC10)"
                  : rc == 0 ? "*** NOT removed: +BACC10 OFF - the game's expiry ends it ***"
                  : rc == -1 ? "*** removal FAULTED ***" : "left to the game's expiry (the item is gone)");
        g_catchIgn = false;
    }
    WeaponCatchDone(it.gen);
    InterlockedIncrement(st.ev == Ev::Catch ? &g_nCatch : &g_nCatchEnd);
    if (st.ev == Ev::Catch) {
        const int side = st.side == 0 ? 1 : 0;
        g_catchTake[side] = it.obj;
        g_catchDist[side] = st.dist;
        if (std::strchr(ignText, '*')) {   // 1.2 (trace 20261213_2130): only when the ignore's removal failed - the clean CATCH line cut
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] CATCH #%u %s hand - weapon %p %.3f m from the hand (reach %.2f), %.0f ms in the air | grip %.2f | the "
                "take follows this tick (the stop call, then WH1's world take)%s",
                it.gen, kSideName[side], it.obj, st.dist, LootReachM, st.flightMs, in.hand[st.side].grip, ignText);
        }
        return;
    }
    const char* what = st.ev == Ev::Landed ? "LANDED - its flying byte +1376 cleared (landed / stuck / hit / pulled back); on the floor it "
                                             "is WH1's pickup"
                     : st.ev == Ev::Expired ? "EXPIRED - still flying at the backstop"
                     : st.ev == Ev::RopeIgnored ? "ROPE - not offered (the Van Crane rope returns it)"
                     : st.ev == Ev::CoopOff ? (solo < 0 ? "CO-OP - catch off (the session did not read - treated as co-op)"
                                                         : "CO-OP - catch off")
                     : !g_catchIdOk ? "LOST - its id did not read when first seen (the instance check's exports?)"
                     : in.gone ? "LOST - the item is gone (destroyed, or another object at its address)"
                               : "LOST - its flying byte did not read";
    // 1.2 (trace 20261213_2130): only LOST or an ignore failure is named - LANDED / EXPIRED / ROPE / CO-OP cut
    const bool lost = st.ev != Ev::Landed && st.ev != Ev::Expired && st.ev != Ev::RopeIgnored && st.ev != Ev::CoopOff;
    if (lost || std::strchr(ignText, '*')) {
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
        LOG("lidhand: [GRIPTHROW] %s #%u | weapon %p | %.0f ms after the hand-off (backstop %.0f) | hands %.2f / %.2f m (reach %.2f)%s", what,
            it.gen, it.obj, st.flightMs, prm.maxTrackMs, in.hand[0].distOk ? in.hand[0].dist : -1.0f,
            in.hand[1].distOk ? in.hand[1].dist : -1.0f, LootReachM, ignText);
    }
    // F5a (trace 20261211_1656): our thrown gun was not caught - nothing to restore (its rounds stayed in the pouch as spare, F5 READ 2;
    // the NOT RESTORED line for this expected outcome cut for 1.2, trace 20261213_2130).
    if (g_gunRec.obj && g_gunRec.obj == it.obj) { g_gunRec = GunRec{}; }
}

// F5a (trace 20261211_1656): the right grip's game-world velocity over the newest span >= spanMs of g_gunW (as the machine's own span).
bool GunWorldVelocity(double spanMs, float v[3], float pos[3])
{
    const GunWorld& W = g_gunW;
    if (W.n < 2) { return false; }
    const int a = (W.head + kGunWorldRing - 1) % kGunWorldRing;
    for (int k = 1; k < W.n; ++k) {
        const int i = (W.head + kGunWorldRing - 1 - k) % kGunWorldRing;
        const double dt = W.t[a] - W.t[i];
        if (dt < spanMs) { continue; }
        if (dt > dlvr::gthrow::kMaxSpanMs || dt <= 0.0) { return false; }
        const float s = static_cast<float>(1000.0 / dt);
        for (int c = 0; c < 3; ++c) {
            v[c] = (W.p[a][c] - W.p[i][c]) * s;
            pos[c] = W.p[a][c];
        }
        return true;
    }
    return false;
}

// F5a: THE THROW (an event). The hold armed and the flight watched BEFORE DropItem - the game's removal and its auto-draw run inside it.
void GunThrowNow(const dlvr::gthrow::Step& st, int type, double now)
{
    ++g_nGunThrow;
    void* const inv = SafeHand0Item(g_player);
    int saved = -1;
    const bool savedOk = inv && InvCountOf(inv, &saved);
    float wv[3] = {}, wp[3] = {};
    const bool velOk = GunWorldVelocity(MeleeSwingWindowMs, wv, wp);
    const float ws = std::sqrt(wv[0] * wv[0] + wv[1] * wv[1] + wv[2] * wv[2]);
    const char* why = !inv ? "hand 0's selected item did not read" : !savedOk ? "its loaded count (item +64) did not read"
                    : !velOk ? "no game-world hand motion over the span (RigGripWorldRead)"
                    : !(ws > 0.01f) ? "the game-world hand velocity is ~0" : nullptr;
    if (why) {
        ++g_nGunRefused;
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
        LOG("lidhand: [GRIPTHROW] GUN THROW #%ld REFUSED - %s | hand 0 type %d InventoryItem %p | forward/up peak %.2f m/s | nothing called, "
            "the gun stays in the hand", g_nGunThrow, why, type, inv, st.relSpeed);
        return;
    }
    const float k = kGunAimM / ws;
    const float pt[3] = { wp[0] + wv[0] * k, wp[1] + wv[1] * k, wp[2] + wv[2] * k };
    // RUN F5B1 fix (trace 20261211_2000): is it the LEFT-wielded gun? A pointer compare only, BEFORE the drop (inv is not read after it)
    const bool thrownLeft = reinterpret_cast<unsigned long long>(inv) == WieldLeftInv();
    WeaponHoldArm();
    ThrowableGripLetGo(false);
    void* const dropped = SafeDropItemAt(g_player, inv, pt);   // inv may be destroyed by its removal - not read after this
    if (dropped && thrownLeft) { WieldLeftEnd("the left gun was thrown"); }
    if (dropped) {
        g_gunRec = GunRec{ dropped, saved, type, now, g_nGunThrow };   // (the GUN THROW #n line cut for 1.2, trace 20261213_2130)
    } else {
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
        LOG("lidhand: [GRIPTHROW] GUN THROW #%ld | hand 0 type %d InventoryItem %p | loaded %d SAVED | forward/up peak %.2f m/s (age %.0f ms, "
            "threshold %.2f) | held %.0f ms | world velocity (%.2f %.2f %.2f) |%.2f| m/s from (%.3f %.3f %.3f) | aim point (%.2f %.2f %.2f) | "
            "hold armed, flight watched | DropItem +B9EEF0 -> *** NONE (faulted / the game returned null) - nothing recorded ***",
            g_nGunThrow, type, inv, saved, st.relSpeed, st.relAgeMs, ThrowReleaseSpeed, st.heldMs, wv[0], wv[1], wv[2], ws, wp[0], wp[1],
            wp[2], pt[0], pt[1], pt[2]);
    }
}

// F5a, THE GUN THROW's tick (trace docs/traces/20261211_1656_gun_throw.md): once per LidHandTick, right before CatchTick (game thread).
// The melee throw's ThrowFrame cannot carry it - the melee update does not run with a gun drawn (DEV RUN SP2). COST: no gun in hand = one
// RightHandItemKind load, one raw squeeze read, one 64-bit interlocked read, the machine's compares; a gun in hand = + one guarded vcall
// (hand 0's type), GetControllerGripPose + GetHeadPose, one atan2 / sin / cos; armed = + RigGripWorldRead. Events only otherwise.
void GunThrowTick()
{
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    const double now = QpcMs(q.QuadPart);
    if (g_gunRec.obj && now - g_gunRec.tMs > kGunRecMs) {
        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
        LOG("lidhand: [GRIPTHROW] GUN ROUNDS #%ld NOT RESTORED - no catch decision on DroppedItem %p within %.0f s of the throw (its flight "
            "was not watched? see the LET-GO / GRIP FLIGHT lines): its %d round(s) stay in the pouch as spare", g_gunRec.n, g_gunRec.obj,
            kGunRecMs / 1000.0, g_gunRec.saved);
        g_gunRec = GunRec{};
    }
    const char* cls = nullptr;
    const int kind = RightHandItemKind(&cls);
    int type = -3;
    bool gun = false;
    // F5b stage 1 Task 6 (trace 20261211_1945): a gun in hand 0 is thrown from the hand that HOLDS it - the left while it is wielded left
    // (side 1 = the left, lidhand's numbering; a left MELEE never reaches here, kind 1). One load.
    const bool gunLeft = WeaponHandLeftGun();
    const int gside = gunLeft ? 1 : 0;
    const Hand ghand = gunLeft ? kLeftHand : kRightHand;
    if (GunThrowEnable && WeaponThrowGrip && g_gunOk && kind == 2 && cls && std::strcmp(cls, "FireWeaponVis") == 0 && (!WeaponHandLeft() || gunLeft)) {
        type = SafeHand0Type(g_player);
        gun = type >= 0 && type < 64 && ((kFirearmMask >> type) & 1ULL) != 0 && type != kCrossbowType;
        static bool s_xbowSaid = false;
        if (type == kCrossbowType && !s_xbowSaid) {
            s_xbowSaid = true;
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] GUN THROW - a crossbow (type 37) is in hand: never thrown (bows / crossbows are out) | logged once");
        }
    }
    // Fed as NO gun - the melee throw's refusals (meleethrow.cpp ThrowFrame): the hold armed (a thrown weapon not removed yet), a throwable
    // busy (ruling R24), the right hand holding a body or a carried / caught item, the player grabbed, the mod menu / calibration screen.
    // Climbing (trace 20261223_1320; a tester lost guns, Jay "Yes"): a press free at its start can be claimed by climbing later, and the
    // let-go's push then threw the gun - an armed throw ends as CancelNoGun, a press begun in a climb never arms.
    const bool blocked = gun && (ClimbOwnsArms() || WeaponHoldArmed() || ThrowableBusy() || BodyGrabHandActive(ghand) || BreakoutPlayerGrabbed() ||
                                 g_hand[gside].item != nullptr || OverlayVisible() || CalibScreenActive());
    dlvr::gthrow::Input in;
    in.tMs = now;
    in.gunInHand = gun && !blocked;
    float sq = 0.0f;
    in.gripOk = GetControllerSqueezeRaw(ghand, sq);
    in.grip = sq;
    const long long gp = GripThrowPressVerdict();
    in.pressId = static_cast<unsigned>(static_cast<unsigned long long>(gp) >> 1);
    in.pressFree = (gp & 1) != 0;
    if (gun) {
        XrPosef g{}, h{};
        in.poseOk = GetControllerGripPose(ghand, g) && GetHeadPose(h);
        if (in.poseOk) {
            in.p[0] = g.position.x; in.p[1] = g.position.y; in.p[2] = g.position.z;
            in.hq[0] = h.orientation.x; in.hq[1] = h.orientation.y; in.hq[2] = h.orientation.z; in.hq[3] = h.orientation.w;
        }
        static bool s_firstSaid = false;
        if (!s_firstSaid) {
            s_firstSaid = true;
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] GUN THROW FIRST GUN TICK (logged unconditionally) - hand 0 type %d (%s) | blocked %d | %s squeeze ok "
                "%d value %.2f | press verdict #%u free %d | pose ok %d", type, cls, blocked ? 1 : 0, gunLeft ? "LEFT" : "right",
                in.gripOk ? 1 : 0, sq, in.pressId, in.pressFree ? 1 : 0, in.poseOk ? 1 : 0);
        }
        static bool s_firstLeftSaid = false;
        if (gunLeft && !s_firstLeftSaid) {
            s_firstLeftSaid = true;
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] GUN THROW FIRST LEFT-GUN TICK (logged unconditionally) - hand 0 type %d | blocked %d | LEFT squeeze ok "
                "%d value %.2f | press verdict #%u free %d | pose ok %d - thrown from the LEFT hand", type, blocked ? 1 : 0,
                in.gripOk ? 1 : 0, sq, in.pressId, in.pressFree ? 1 : 0, in.poseOk ? 1 : 0);
        }
    }
    const dlvr::gthrow::Step st = g_gun.Update(in, ThrowReleaseSpeed, MeleeSwingWindowMs);
    using dlvr::gthrow::Ev;
    if (st.ev == Ev::Armed) { g_gunW.head = g_gunW.n = 0; }
    if (g_gun.armed() || st.ev == Ev::Throw) {
        float wp[3], wr[9];
        long long wq = 0;
        if (RigGripWorldRead(gside, wp, wr, &wq) && wq) {   // F5b: the gun hand's game-world grip (1 = left, MeleeGripPublish)
            GunWorld& W = g_gunW;
            const double wt = QpcMs(wq);
            const int last = (W.head + kGunWorldRing - 1) % kGunWorldRing;
            if (W.n == 0 || W.t[last] != wt) {
                W.t[W.head] = wt;
                W.p[W.head][0] = wp[0]; W.p[W.head][1] = wp[1]; W.p[W.head][2] = wp[2];
                W.head = (W.head + 1) % kGunWorldRing;
                if (W.n < kGunWorldRing) { ++W.n; }
            }
        }
    }
    if (st.ev == Ev::Throw) {
        GunThrowNow(st, type, now);
    }   // (the GUN CANCEL lines cut for 1.2, trace 20261213_2130)
}

}  // namespace

// ---- D0, THE DOOR PROBE (test 6; plan "D1 - doors by hand", MAIN 2026-12-18 "YES, for test 6"): LOG ONLY - nothing is written to a door
// or a trigger. HUD side (DoorProbeOnGather): every gathered DoorDI once ([DOORPROBE] DOOR) and every gathered trigger no lidhand kind
// claims once ([DOORPROBE] OTHER TRIGGER - the cutscene doors, D2); 64 objects at most. Game side (DoorProbeGrip): a grip press within
// kDoorProbeGripM of a seen door's handle ([DOORPROBE] GRIP), 100 at most. The doors seen go HUD -> game as single aligned pointers.
constexpr int   kDoorProbeRing = 16;
constexpr float kDoorProbeGripM = 0.30f;
void* volatile  g_doorSeen[kDoorProbeRing] = {};
LONG            g_doorSeenNext = 0;

// an element's world matrix: its parent's world . its local (false = unread)
bool DoorElemWorld(void* obj, int elem, float out[12])
{
    float pw[12], loc[12];
    if (elem < 0 || !SafeParentWorld(obj, elem, pw) || !SafeLocal(obj, elem, loc)) { return false; }
    Mul34(pw, loc, out);
    return true;
}

// the stage key for the object's current state (the read half of SafeOpenJump - nothing is played)
int DoorStageKey(void* obj)
{
    __try {
        const uintptr_t vt = *reinterpret_cast<const uintptr_t*>(obj);
        const StageKeyFn kf = *reinterpret_cast<const StageKeyFn*>(vt + kStageKeySlotOff);
        return kf(obj);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -2; }
}

void DoorProbe2Parts(void* obj, int nEl);   // D1 probe v2, below

void DoorProbeOnGather(void* obj, void* player)
{
    // door_grip_open keeps the ring of gathered doors whatever the probe does (no cap; one ring slot per distinct door)
    if (DoorGripOpen && obj && g_vtDoor && IsVt(obj, g_vtDoor)) {
        bool in = false;
        for (int k = 0; k < kDoorProbeRing && !in; ++k) { in = g_doorSeen[k] == obj; }
        if (!in) { const LONG slot = InterlockedIncrement(&g_doorSeenNext) - 1; g_doorSeen[slot % kDoorProbeRing] = obj; }
    }
    if (!DoorProbe || !obj) { return; }
    static void* s_said[64] = {};
    static int   s_n = 0;
    for (int k = 0; k < s_n; ++k) { if (s_said[k] == obj) { return; } }
    if (s_n >= 64) { return; }
    s_said[s_n++] = obj;
    char cls[96] = "(no RTTI)";
    RttiClassNameOf(reinterpret_cast<uintptr_t>(obj), cls, sizeof(cls));
    char mesh[96] = "(name not read)";
    if (g_getMeshName) { SafeMeshName(obj, mesh, sizeof(mesh)); }
    int action = -999;
    SafeAction(obj, player, &action);
    const int state = State(obj);
    if (!(g_vtDoor && IsVt(obj, g_vtDoor))) {
        // [PROBE: DOORPROBE] gate=door_probe  site=FLAT  log-only=yes
        LOG("lidhand: [DOORPROBE] OTHER TRIGGER %p class %s mesh '%s' | action %d | word +824 %d (the state, if a PersistentTriggerObjectDI) "
            "| %d of 64 objects", obj, cls, mesh, action, state, s_n);
        return;
    }
    if (!DoorGripOpen) { const LONG slot = InterlockedIncrement(&g_doorSeenNext) - 1; g_doorSeen[slot % kDoorProbeRing] = obj; }
    int nEl = -1, eDoor = -1, eHandle = -1;
    SafeElemNum(obj, &nEl);
    SafeElemId(obj, "bone_door", &eDoor);
    SafeElemId(obj, "bone_handle", &eHandle);
    float Wd[12] = {}, Wh[12] = {}, Ld[12] = {};
    const bool dOk = DoorElemWorld(obj, eDoor, Wd);
    const bool hOk = DoorElemWorld(obj, eHandle, Wh);
    const bool lOk = eDoor >= 0 && SafeLocal(obj, eDoor, Ld);
    float box[6] = {};
    const bool bOk = SafeBox(obj, box);
    const float dh = dOk && hOk ? std::sqrt((Wd[3] - Wh[3]) * (Wd[3] - Wh[3]) + (Wd[7] - Wh[7]) * (Wd[7] - Wh[7]) +
                                            (Wd[11] - Wh[11]) * (Wd[11] - Wh[11])) : -1.0f;
    // [PROBE: DOORPROBE] gate=door_probe  site=FLAT  log-only=yes
    LOG("lidhand: [DOORPROBE] DOOR %p class %s mesh '%s' | state %d, action %d, stage key %d | elements %d | bone_door %d world "
        "(%.3f, %.3f, %.3f)%s, local rot [%.3f %.3f %.3f / %.3f %.3f %.3f / %.3f %.3f %.3f] pos (%.3f, %.3f, %.3f)%s | bone_handle %d world "
        "(%.3f, %.3f, %.3f)%s, %.3f m from bone_door | box %s(%.2f, %.2f, %.2f)..(%.2f, %.2f, %.2f) | %d of 64 objects", obj, cls, mesh,
        state, action, DoorStageKey(obj), nEl, eDoor, Wd[3], Wd[7], Wd[11], dOk ? "" : " UNREAD", Ld[0], Ld[1], Ld[2], Ld[4], Ld[5],
        Ld[6], Ld[8], Ld[9], Ld[10], Ld[3], Ld[7], Ld[11], lOk ? "" : " UNREAD", eHandle, Wh[3], Wh[7], Wh[11], hOk ? "" : " UNREAD", dh,
        bOk ? "" : "UNREAD ", box[0], box[1], box[2], box[3], box[4], box[5], s_n);
    DoorProbe2Parts(obj, nEl);   // D1 probe v2: the door's parts (log only)
}

// a grip press (game thread): the nearest seen door's handle (else its door bone, else its box), within kDoorProbeGripM
void DoorProbeGrip(int side, const float hw[3])
{
    static LONG s_n = 0;
    if (!DoorProbe || !g_vtDoor || s_n >= 100) { return; }
    void* best = nullptr;
    float bd = 1.0e9f;
    const char* what = "";
    for (int k = 0; k < kDoorProbeRing; ++k) {
        void* obj = g_doorSeen[k];
        if (!obj || !IsVt(obj, g_vtDoor)) { continue; }
        int eh = -1, ed = -1;
        SafeElemId(obj, "bone_handle", &eh);
        SafeElemId(obj, "bone_door", &ed);
        float W[12], p[3];
        const char* w = "bone_handle";
        if (DoorElemWorld(obj, eh, W) || (w = "bone_door", DoorElemWorld(obj, ed, W))) {
            p[0] = W[3]; p[1] = W[7]; p[2] = W[11];
        } else {
            float b[6];
            if (!SafeBox(obj, b)) { continue; }
            w = "the box";
            const float d = looting::BoxDist(b, hw);
            if (d < bd) { bd = d; best = obj; what = w; }
            continue;
        }
        const float d = std::sqrt((p[0] - hw[0]) * (p[0] - hw[0]) + (p[1] - hw[1]) * (p[1] - hw[1]) + (p[2] - hw[2]) * (p[2] - hw[2]));
        if (d < bd) { bd = d; best = obj; what = w; }
    }
    if (!best || bd > kDoorProbeGripM) { return; }
    const LONG n = InterlockedIncrement(&s_n);
    uintptr_t h = 0, pick = 0;
    const uintptr_t pl = reinterpret_cast<uintptr_t>(g_player);
    const bool pickOk = pl && ReadPtr(pl + 5272, &h) && h && ReadPtr(pl + 5280, &pick);
    // [PROBE: DOORPROBE] gate=door_probe  site=HEADSET  log-only=yes
    LOG("lidhand: [DOORPROBE] GRIP %s hand: door %p %.3f m from the handle (measured to %s) | state %d | the game's pick %p (%s) | "
        "%ld of 100", kSideName[side], best, bd, what, State(best), reinterpret_cast<void*>(pick),
        !pickOk ? "unread" : pick == reinterpret_cast<uintptr_t>(best) ? "THIS door" : pick ? "something else" : "none", n);
}

// DOORS BY THE HANDLE (WEAPONS DH1, round 19; the rules are doorhand_logic.h). An empty hand's grip within 0.20 m of the door's handle part (else of
// its free edge at 1.0 m), or at the leaf's edge as before, runs the game's own execute once, when its CanExecute agrees: the game swings the door
// its own way. The press is the door's (LidHandPoll / LidHandDoorPollLate, on the pad): no holster, loot query or bumper gets it too. An open hand or
// the held weapon's that goes into a SHUT door (state 2, action 6) at the handle's half does the same. While the grip is held the hand is drawn on
// the handle (LidHandDoorPin). Nothing is written to the door. Everything here runs on the game thread, but for the volatile words.
struct DoorInfo {
    void* obj = nullptr;
    int   gid = -1;
    int   leafElem = -1, nHandle = 0;
    int   handleElem[4] = {};
    float handleAt[4][3] = {};      // in that element's own frame
    doorhand::Leaf leaf;
    float was[12] = {};             // the leaf's last world matrix
    ULONGLONG movedMs = 0, calledMs = 0;
    char  mesh[64] = "(name not read)";
};
DoorInfo g_doorInfo[kDoorProbeRing];
struct DoorSide {
    doorhand::Approach approach;
    doorhand::Push push;
    void* pushDoor = nullptr;
    bool  down = false;
    ULONGLONG pressMs = 0;          // != 0: this press near a door is not answered for yet
    float pressM = -1.0f, pressBoxM = -1.0f;
    doorhand::Why pressWhy = doorhand::Why::None;
    DoorInfo* pressDoor = nullptr;
    DoorInfo* cand = nullptr;
    float hwWas[3] = {}, mps = 0.0f;
    ULONGLONG hwMs = 0;
    ULONGLONG tick2Ms = 0;          // the locked door's second tick is due
    bool  storyWas = false;         // SD1: the hand was at a story door last tick
    // the hold (drawing only)
    DoorInfo* hold = nullptr;
    float holdAt[3] = {};
};
DoorSide g_doorSide[2];
struct DoorWatch { DoorInfo* d = nullptr; ULONGLONG at = 0; int state = -1; const char* how = ""; } g_doorWatch;
// game -> pad: the hand's distance to a door that would take its grip (mm, -1 = none), and when that was
volatile LONG   g_doorMm[2] = { -1, -1 }, g_doorAtHandle[2] = {};
volatile LONG64 g_doorMs[2] = {};
volatile LONG64 g_useTapUntil = 0;                       // SD1, game -> pad: hold the use button until then
volatile LONG   g_doorReq[2] = {}, g_doorOwns[2] = {};   // pad -> game: a press is the door's (once) / while it is held
doorhand::Press g_doorPress[2];                          // pad thread
LONG g_doorLines = 0;
bool DoorSay() { return g_doorLines++ < 400; }

bool DoorElemRead(void* obj, int e, char* name, size_t cap, float ext[8])
{
    name[0] = 0;
    __try {
        if (g_elemName) { const char* p = g_elemName(obj, e); if (p) { strncpy_s(name, cap, p, _TRUNCATE); } }
        return g_elemExtLocal && g_elemExtLocal(obj, ext, e) != nullptr;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// the door's parts, read once per object (its engine id: a freed block can hold another door)
DoorInfo* DoorInfoOf(void* obj)
{
    int gid = -1;
    bool dying = false;
    if (!ObjIdentity(obj, &gid, &dying) || dying) { return nullptr; }
    DoorInfo* slot = nullptr;
    for (DoorInfo& d : g_doorInfo) {
        if (d.obj == obj && d.gid == gid) { return &d; }
        if (d.obj == obj) { slot = &d; }
    }
    static int s_next = 0;
    if (!slot) { slot = &g_doorInfo[s_next++ % kDoorProbeRing]; }
    for (DoorSide& s : g_doorSide) {   // nothing keeps pointing at what this slot was
        if (s.hold == slot) { s.hold = nullptr; }
        if (s.cand == slot) { s.cand = nullptr; }
        if (s.pressDoor == slot) { s.pressDoor = nullptr; s.pressMs = 0; }
    }
    if (g_doorWatch.d == slot) { g_doorWatch = DoorWatch{}; }
    *slot = DoorInfo{};
    DoorInfo& d = *slot;
    d.obj = obj;
    d.gid = gid;
    if (g_getMeshName) { SafeMeshName(obj, d.mesh, sizeof(d.mesh)); }
    int n = 0;
    SafeElemNum(obj, &n);
    for (int e = 0; e < n && e < 16; ++e) {
        char name[64];
        float ext[8] = {};
        const bool ok = DoorElemRead(obj, e, name, sizeof(name), ext);
        if (ok && (d.leafElem < 0 || std::strcmp(name, "bone_door") == 0)) {
            doorhand::Leaf f;
            for (int k = 0; k < 3; ++k) { f.lo[k] = ext[k]; f.hi[k] = ext[3 + k]; }
            if (f.Ok()) { d.leaf = f; d.leafElem = e; }
        }
        if (doorhand::IsHandlePart(name) && d.nHandle < 4) {
            d.handleElem[d.nHandle] = e;
            // the animated handle's middle; the others are points already
            if (ok && std::strcmp(name, "bone_handle") == 0) { for (int k = 0; k < 3; ++k) { d.handleAt[d.nHandle][k] = 0.5f * (ext[k] + ext[3 + k]); } }
            ++d.nHandle;
        }
    }
    if (d.nHandle == 0 && d.leafElem >= 0) {
        d.handleElem[0] = d.leafElem;
        doorhand::EdgeHandle(d.leaf, d.handleAt[0]);
        d.nHandle = 1;
    }
    float W[12];
    if (d.leafElem >= 0 && SafeElemWorld(obj, d.leafElem, W)) { memcpy(d.was, W, sizeof(W)); }
    if (DoorSay()) {
        // [PROBE: DOORGRIP] gate=door_grip_open  site=HEADSET  log-only=no
        LOG("lidhand: [DOORGRIP] HANDLE of door %p '%s': %d point(s), %s | leaf part %d, %.2f x %.2f m", obj, d.mesh, d.nHandle,
            d.nHandle == 0 ? "*** none, the box rule only ***" : d.leafElem >= 0 && d.handleElem[0] == d.leafElem ? "the free edge at 1.0 m (no handle part)"
            : "from its handle part", d.leafElem, d.leaf.hi[0] - d.leaf.lo[0], d.leaf.hi[1] - d.leaf.lo[1]);
    }
    return slot;
}

float DoorHandleDist(const DoorInfo& d, const float hw[3])
{
    float best = -1.0f;
    for (int k = 0; k < d.nHandle; ++k) {
        float W[12], p[3];
        if (!SafeElemWorld(d.obj, d.handleElem[k], W)) { continue; }
        doorhand::ToWorld(W, d.handleAt[k], p);
        const float m = doorhand::Dist(p, hw);
        if (best < 0.0f || m < best) { best = m; }
    }
    return best;
}

bool DoorAlive(const DoorInfo* d)
{
    int gid = -1;
    bool dying = false;
    return d && d->obj && IsVt(d->obj, g_vtDoor) && ObjIdentity(d->obj, &gid, &dying) && !dying && gid == d->gid;
}

doorhand::Why DoorUsable(const DoorInfo& d, ULONGLONG now, int* action, int* state)
{
    *state = State(d.obj);
    *action = -1;
    if (d.movedMs && now - d.movedMs < 200) { return doorhand::Why::Swings; }
    if (d.calledMs && now - d.calledMs < 400) { return doorhand::Why::Again; }
    if (*state == doorhand::kStateLocked) { return doorhand::Why::Locked; }
    bool ce = false;
    if (!SafeAction(d.obj, g_player, action) || !SafeCanExecute(d.obj, g_player, *action, &ce)) { return doorhand::Why::Unread; }
    return ce ? doorhand::Why::None : doorhand::Why::Refused;
}

void DoorCall(DoorInfo& d, int side, const char* how, float m, int action, int state, ULONGLONG now)
{
    const bool called = SafeExecute(g_player, d.obj);
    d.calledMs = now;
    if (called) { PulseController(side == 0 ? kRightHand : kLeftHand, 0.5f, 40); }
    g_doorWatch = DoorWatch{ &d, now, state, how };
    if (DoorSay()) {
        // [PROBE: DOORGRIP] gate=door_grip_open  site=HEADSET  log-only=no
        LOG("lidhand: [DOORGRIP] %s hand %s door %p '%s' (%.2f m): action %d, CanExecute 1, execute %s, state %d -> %d", kSideName[side], how, d.obj,
            d.mesh, m, action, called ? "called" : "*** FAULTED ***", state, State(d.obj));
    }
}

// once per tick, before the hands: the doors near a hand, whether they move, and what the last call did
int DoorNearTick(const float hands[2][3], const bool have[2], ULONGLONG now, DoorInfo* out[4])
{
    int n = 0;
    for (int k = 0; k < kDoorProbeRing && n < 4; ++k) {
        void* obj = g_doorSeen[k];
        float b[6];
        if (!obj || !IsVt(obj, g_vtDoor) || !SafeBox(obj, b)) { continue; }
        const float m = std::fmin(have[0] ? looting::BoxDist(b, hands[0]) : 9.0f, have[1] ? looting::BoxDist(b, hands[1]) : 9.0f);
        if (m > 1.0f) { continue; }
        DoorInfo* d = DoorInfoOf(obj);
        if (!d) { continue; }
        float W[12];
        if (d->leafElem >= 0 && SafeElemWorld(obj, d->leafElem, W)) {
            float most = 0.0f;
            for (int i = 0; i < 12; ++i) { most = std::fmax(most, std::fabs(W[i] - d->was[i])); }
            if (most > 0.002f) { d->movedMs = now; }
            memcpy(d->was, W, sizeof(W));
        }
        out[n++] = d;
    }
    if (g_doorWatch.d && now - g_doorWatch.at > 700) {
        const DoorInfo* d = g_doorWatch.d;
        if (DoorAlive(d) && DoorSay()) {
            const bool moved = d->movedMs > g_doorWatch.at;
            const int s = State(d->obj);
            // test 16: 'metal_door_a' took the call (action 68, state 21) and nothing moved - the old line said "the game swings it"
            LOG("lidhand: [DOORGRIP] RESULT door %p '%s' 0.7 s after it was %s: state %d -> %d, the leaf %s", d->obj, d->mesh, g_doorWatch.how, g_doorWatch.state, s,
                moved ? "SWINGS" : s != g_doorWatch.state ? "has not moved, its state changed" : "*** HAS NOT MOVED, nothing changed ***");
        }
        g_doorWatch = DoorWatch{};
    }
    return n;
}

// SD1 (MAIN, round 20). Test 17, 09:27:28: the door into the next scene is no DoorDI but an InteractiveMovieTrigger ('helper_box_a.msh', action 6
// "Open"), which only the game's X takes; the grip on its handle became a climbing hold (09:27:31). While the game itself OFFERS such a trigger (its
// pick: the player stands at it and looks at it) an empty hand within kStoryDoorM of its box takes it: the press is the door's, no climb starts, and
// the game gets its own X. nullptr = none; *m = the hand's distance when one is offered (-1 = none is).
void* StoryDoorOffered(const float hw[3], float* m)
{
    *m = -1.0f;
    uintptr_t h = 0, pick = 0;
    const uintptr_t pl = reinterpret_cast<uintptr_t>(g_player);
    if (!g_vtMovie || !pl || !ReadPtr(pl + 5272, &h) || !h || !ReadPtr(pl + 5280, &pick) || !pick) { return nullptr; }
    void* obj = reinterpret_cast<void*>(pick);
    float b[6];
    if (!IsVt(obj, g_vtMovie) || !SafeBox(obj, b)) { return nullptr; }
    *m = looting::BoxDist(b, hw);
    if (*m > doorhand::kStoryDoorM) { return nullptr; }
    int action = -1;
    bool ce = false;
    if (!SafeAction(obj, g_player, &action) || action != doorhand::kActionOpen || !SafeCanExecute(obj, g_player, action, &ce) || !ce) { return nullptr; }
    return obj;
}

void DoorHandTick(int side, bool haveHand, const float hw[3], bool down, bool busyHand, DoorInfo* const* doors, int nDoors, ULONGLONG now)
{
    using doorhand::Why;
    DoorSide& s = g_doorSide[side];
    const Hand hand = side == 0 ? kRightHand : kLeftHand;
    if (s.tick2Ms && now >= s.tick2Ms) { s.tick2Ms = 0; PulseController(hand, 0.8f, 30); }
    const bool edge = down && !s.down;
    s.down = down;
    s.cand = nullptr;
    float anchor[3], cby, sby, head[3];
    if (!haveHand || !RigTrackingFrameRead(anchor, &cby, &sby, head, nullptr)) {
        InterlockedExchange(&g_doorMm[side], -1);
        InterlockedExchange(&g_doorAtHandle[side], 0);
        InterlockedExchange(&g_doorReq[side], 0);
        s.hold = nullptr;
        s.pressMs = 0;
        return;
    }
    // the hand's own speed, from the head (a walk past a door is no approach)
    const float own[3] = { hw[0] - anchor[0], hw[1] - anchor[1], hw[2] - anchor[2] };
    if (!s.hwMs || now - s.hwMs > 200) { s.hwMs = now; memcpy(s.hwWas, hw, sizeof(s.hwWas)); s.mps = 0.0f; }
    else if (now - s.hwMs >= 30) {
        s.mps = doorhand::Dist(hw, s.hwWas) * 1000.0f / static_cast<float>(now - s.hwMs);
        s.hwMs = now;
        memcpy(s.hwWas, hw, sizeof(s.hwWas));
    }
    const bool empty = FistSwapHandEmpty(reinterpret_cast<uintptr_t>(g_player), side);
    const Why hands = ClimbOwnsArms() ? Why::Climbs : g_carried[side] || BodyGrabHandActive(hand) ? Why::Carries : busyHand || g_busy[side] ? Why::Busy
                    : !empty ? Why::HandFull : Why::None;
    // the nearest door: by the handle first, else by the box rule
    DoorInfo* best = nullptr;
    DoorInfo* nearest = nullptr;
    float bestM = 9.0f, nearM = 9.0f, nearHandleM = -1.0f, handleM = -1.0f;
    bool atHandle = false;
    for (int k = 0; k < nDoors; ++k) {
        float b[6];
        if (!SafeBox(doors[k]->obj, b)) { continue; }
        const float hm = DoorHandleDist(*doors[k], hw), bm = looting::BoxDist(b, hw);
        const float cx = (b[0] + b[3]) * 0.5f, cz = (b[2] + b[5]) * 0.5f;
        const float off = std::sqrt((hw[0] - cx) * (hw[0] - cx) + (hw[2] - cz) * (hw[2] - cz));
        if (bm < nearM) { nearM = bm; nearest = doors[k]; nearHandleM = hm; }
        if (hm >= 0.0f && (handleM < 0.0f || hm < handleM)) { handleM = hm; }
        const bool h = hm >= 0.0f && hm <= doorhand::kHandleM;
        if (!h && !doorhand::BoxRule(hw[1] - b[1], off, bm)) { continue; }
        const float m = h ? hm : bm;
        if ((h && !atHandle) || (h == atHandle && m < bestM)) { best = doors[k]; bestM = m; atHandle = h; }
    }
    int action = -1, state = -1;
    const Why door = best ? DoorUsable(*best, now, &action, &state) : Why::TooFar;
    s.cand = hands == Why::None ? best : nullptr;
    float storyM = -1.0f;
    void* const story = hands == Why::None && !best ? StoryDoorOffered(hw, &storyM) : nullptr;
    InterlockedExchange(&g_doorMm[side], s.cand ? static_cast<LONG>(bestM * 1000.0f) : story ? static_cast<LONG>(storyM * 1000.0f) : -1);
    InterlockedExchange(&g_doorAtHandle[side], story || (s.cand && atHandle) ? 1 : 0);
    if (story && !s.storyWas && !down) {
        PulseController(hand, 0.25f, 15);
        if (DoorSay()) { LOG("lidhand: [STORYDOOR] AT DOOR %s hand, %.2f m from the box of trigger %p the game offers to open: one tick", kSideName[side], storyM, story); }
    }
    s.storyWas = story != nullptr;
    if (story && InterlockedExchange(&g_doorReq[side], 0)) {
        InterlockedExchange64(&g_useTapUntil, static_cast<LONG64>(now + doorhand::kUseTapMs));
        PulseController(hand, 0.5f, 40);
        if (DoorSay()) {
            LOG("lidhand: [STORYDOOR] OPENS by the %s hand's grip, %.2f m from its box: trigger %p, the game's own use button for %llu ms", kSideName[side],
                storyM, story, doorhand::kUseTapMs);
        }
    } else if (edge && storyM > doorhand::kStoryDoorM && storyM < 3.0f && DoorSay()) {
        LOG("lidhand: [STORYDOOR] %s press %.2f m from the box of a door the game offers: too far (reach %.2f)", kSideName[side], storyM, doorhand::kStoryDoorM);
    }
    InterlockedExchange64(&g_doorMs[side], static_cast<LONG64>(now));
    const bool just = door == Why::Swings || door == Why::Again;   // it has just been used: the approach has had its say
    if (s.approach.Step(hands == Why::None && (door == Why::None || !best || just) ? handleM : -1.0f, s.mps, !down && !just, now)) {
        PulseController(hand, 0.25f, 15);
        if (DoorSay()) { LOG("lidhand: [DOORGRIP] AT HANDLE %s hand, %.2f m from the handle of a door it can use: one tick", kSideName[side], handleM); }
    }
    if (edge && nearest && nearM <= doorhand::kSayM) {
        s.pressMs = now;
        s.pressDoor = nearest;
        s.pressM = nearHandleM;
        s.pressBoxM = nearM;
        s.pressWhy = hands != Why::None ? hands : best ? Why::None : Why::TooFar;
    }
    if (InterlockedExchange(&g_doorReq[side], 0) && s.cand) {
        s.pressMs = 0;
        if (atHandle && best->leafElem >= 0) {
            float W[12];
            if (SafeElemWorld(best->obj, best->leafElem, W)) { doorhand::ToLocal(W, hw, s.holdAt); s.hold = best; }
        }
        if (door == Why::None) { DoorCall(*best, side, atHandle ? "GRIPS the handle of" : "grips the edge of", bestM, action, state, now); }
        else {
            if (door == Why::Locked || door == Why::Refused) { PulseController(hand, 0.8f, 30); s.tick2Ms = now + 110; }
            if (DoorSay()) {
                LOG("lidhand: [DOORGRIP] %s hand at door %p '%s' (%.2f m): NOTHING - %s | state %d, action %d", kSideName[side], best->obj, best->mesh, bestM,
                    doorhand::Text(door), state, action);
            }
        }
    }
    // a press near a door that did nothing: why, once, when it can no longer become the door's
    if (s.pressMs && (now - s.pressMs > doorhand::Press::kLateMs + 60 || !down)) {
        const Why w = s.pressWhy != Why::None ? s.pressWhy : Why::Owned;
        if (s.pressDoor && DoorSay()) {
            LOG("lidhand: [DOORGRIP] %s press %.2f m from door '%s' (its handle %.2f m): NOTHING - %s", kSideName[side], s.pressBoxM, s.pressDoor->mesh, s.pressM,
                doorhand::Text(w));
        }
        s.pressMs = 0;
    }
    // the hold: until the grip opens, or the door has taken the handle out of reach
    if (s.hold) {
        float W[12], p[3];
        if (!down || !DoorAlive(s.hold) || !SafeElemWorld(s.hold->obj, s.hold->leafElem, W)) { s.hold = nullptr; }
        else {
            doorhand::ToWorld(W, s.holdAt, p);
            if (doorhand::HoldOver(doorhand::Dist(p, anchor), doorhand::Dist(p, hw))) { s.hold = nullptr; }
        }
    }
    // the push
    float sq = 0.0f;
    const bool free = !ClimbOwnsArms() && !g_carried[side] && !BodyGrabHandActive(hand) && !busyHand && !OverlayVisible() &&
                      (!empty || !GetControllerSqueeze(hand, sq) || sq < 0.35f);
    float W[12], l[3], hl[3], gap = 0.0f;
    if (DoorPushOpen && free && nearest && nearM < 0.5f && nearest->leafElem >= 0 && SafeElemWorld(nearest->obj, nearest->leafElem, W)) {
        if (s.pushDoor != nearest->obj) { s.push = doorhand::Push{}; s.pushDoor = nearest->obj; }
        doorhand::ToLocal(W, hw, l);
        doorhand::ToLocal(W, anchor, hl);
        int pa = -1, ps = -1;
        const bool can = doorhand::HandleHalf(nearest->leaf, l) && doorhand::FaceGap(nearest->leaf, hl[2], l[2], &gap) && State(nearest->obj) == doorhand::kStateClosed &&
                         DoorUsable(*nearest, now, &pa, &ps) == Why::None && pa == doorhand::kActionOpen;
        const float toHead = hl[2] > 0.0f ? 1.0f : -1.0f;
        const float along = toHead * (W[2] * own[0] + W[6] * own[1] + W[10] * own[2]);
        if (s.push.Step(can, gap, along, now)) {
            const float mps = s.push.mps;
            DoorCall(*nearest, side, empty ? "PUSHES" : "PUSHES (with what it holds)", gap, pa, ps, now);
            if (DoorSay()) { LOG("lidhand: [DOORGRIP] PUSH %s hand into the leaf at %.1f m/s, %.2f m from the hinge line", kSideName[side], mps, std::fabs(l[0])); }
        }
    } else { s.push = doorhand::Push{}; s.pushDoor = nullptr; }
}
// ---- D1 PROBE v2 (test 7; MAIN 2026-12-18 "D1 step 1: YES"): LOG ONLY - nothing is written to a door. The school doors have no
// bone_door / bone_handle (D0), so the hinge is MEASURED from the game's own swing. HUD side (DoorProbe2Parts, from DoorProbeOnGather):
// per door once, its world xform and every part's name / parent / local extents / local position ([DOORPROBE2] WHOLE, [DOORPROBE2]
// PART). Game side (DoorProbe2Tick): a seen door whose state changes is sampled every tick - the object's world xform and each part's
// world matrix - until 1.5 s after its LAST state change (4 s at most); then for the object and each part that turned, the turning line
// (axis + a point on it) is solved from the start and end matrices, in world and in the door's START frame ([DOORPROBE2] HINGE); nothing
// turned -> [DOORPROBE2] NOTHING MOVED. One swing at a time, 24 swings at most.
constexpr int   kDoor2MaxParts = 8;
constexpr float kDoor2QuietSec = 1.5f;
constexpr float kDoor2MaxSec = 4.0f;
constexpr int   kDoor2Series = 40;   // the angle every 0.1 s

void DoorProbe2Parts(void* obj, int nEl)
{
    float X[12] = {}, box[6] = {};
    const bool xOk = SafeGetXform(obj, X);
    const bool bOk = SafeBox(obj, box);
    // [PROBE: DOORPROBE2] gate=door_probe  site=FLAT  log-only=yes
    LOG("lidhand: [DOORPROBE2] WHOLE door %p | world xform%s rows [%.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f / %.3f %.3f %.3f %.3f] | "
        "world box %s(%.2f, %.2f, %.2f)..(%.2f, %.2f, %.2f) | %d parts | names %s, local extents %s", obj, xOk ? "" : " UNREAD", X[0], X[1],
        X[2], X[3], X[4], X[5], X[6], X[7], X[8], X[9], X[10], X[11], bOk ? "" : "UNREAD ", box[0], box[1], box[2], box[3], box[4], box[5],
        nEl, g_elemName ? "read" : "MISSING", g_elemExtLocal ? "read" : "MISSING");
    for (int e = 0; e < nEl && e < kDoor2MaxParts; ++e) {
        char name[64] = "(unread)";
        float ext[8] = {}, loc[12] = {};
        int parent = -9;
        bool eOk = false;
        __try {
            if (g_elemName) {
                const char* p = g_elemName(obj, e);
                if (p) { strncpy_s(name, sizeof(name), p, _TRUNCATE); }
            }
            if (g_elemExtLocal) { eOk = g_elemExtLocal(obj, ext, e) != nullptr; }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { eOk = false; }
        SafeElemParent(obj, e, &parent);
        const bool lOk = SafeLocal(obj, e, loc);
        // [PROBE: DOORPROBE2] gate=door_probe  site=FLAT  log-only=yes
        LOG("lidhand: [DOORPROBE2] PART door %p part %d of %d '%s' parent %d | local extents %s(%.3f, %.3f, %.3f)..(%.3f, %.3f, %.3f) size "
            "%.3f x %.3f x %.3f | local pos%s (%.3f, %.3f, %.3f)", obj, e, nEl, name, parent, eOk ? "" : "UNREAD ", ext[0], ext[1], ext[2],
            ext[3], ext[4], ext[5], ext[3] - ext[0], ext[4] - ext[1], ext[5] - ext[2], lOk ? "" : " UNREAD", loc[3], loc[7], loc[11]);
    }
}

namespace {

// the rotation angle (degrees) of b relative to a (rotation parts only)
float Door2Angle(const float a[12], const float b[12])
{
    // trace(Rb . Ra^T) = sum over i, j of b[i][j] * a[i][j]
    float tr = 0.0f;
    for (int i = 0; i < 3; ++i) { for (int j = 0; j < 3; ++j) { tr += b[4 * i + j] * a[4 * i + j]; } }
    const float c = std::fmax(-1.0f, std::fmin(1.0f, 0.5f * (tr - 1.0f)));
    return std::acos(c) * 57.2957795f;
}

// the turning line from a to b: world axis u, the point on the line nearest a's position, the slide along u, and the move of a's origin
bool Door2Line(const float a[12], const float b[12], float u[3], float c[3], float* slide)
{
    float R[9];   // R = Rb . Ra^T
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            R[3 * i + j] = b[4 * i + 0] * a[4 * j + 0] + b[4 * i + 1] * a[4 * j + 1] + b[4 * i + 2] * a[4 * j + 2];
        }
    }
    const float pa[3] = { a[3], a[7], a[11] };
    float t[3];   // t = pb - R . pa
    for (int i = 0; i < 3; ++i) { t[i] = b[4 * i + 3] - (R[3 * i] * pa[0] + R[3 * i + 1] * pa[1] + R[3 * i + 2] * pa[2]); }
    u[0] = R[7] - R[5];
    u[1] = R[2] - R[6];
    u[2] = R[3] - R[1];
    const float n = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (n < 1.0e-4f) { return false; }
    for (int i = 0; i < 3; ++i) { u[i] /= n; }
    *slide = u[0] * t[0] + u[1] * t[1] + u[2] * t[2];
    const float tp[3] = { t[0] - *slide * u[0], t[1] - *slide * u[1], t[2] - *slide * u[2] };
    // (I - R + u u^T) c = t_perp -> c is the line's point nearest the world origin
    float M[9];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) { M[3 * i + j] = (i == j ? 1.0f : 0.0f) - R[3 * i + j] + u[i] * u[j]; }
    }
    const float det = M[0] * (M[4] * M[8] - M[5] * M[7]) - M[1] * (M[3] * M[8] - M[5] * M[6]) + M[2] * (M[3] * M[7] - M[4] * M[6]);
    if (std::fabs(det) < 1.0e-6f) { return false; }
    float co[3];
    for (int k = 0; k < 3; ++k) {   // Cramer: column k replaced by t_perp
        float m[9];
        for (int i = 0; i < 9; ++i) { m[i] = M[i]; }
        for (int i = 0; i < 3; ++i) { m[3 * i + k] = tp[i]; }
        co[k] = (m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6])) / det;
    }
    // slide the point along the line to the one nearest a's position
    const float s = u[0] * (pa[0] - co[0]) + u[1] * (pa[1] - co[1]) + u[2] * (pa[2] - co[2]);
    for (int i = 0; i < 3; ++i) { c[i] = co[i] + s * u[i]; }
    return true;
}

struct Door2Swing {
    void*   obj = nullptr;
    int     nParts = 0;
    int     state0 = -1, stateNow = -1, changes = 0;
    int64_t q0 = 0, qLast = 0;
    float   start[1 + kDoor2MaxParts][12] = {};
    float   now[1 + kDoor2MaxParts][12] = {};
    bool    ok[1 + kDoor2MaxParts] = {};
    float   series[1 + kDoor2MaxParts][kDoor2Series] = {};
    int     nSeries = 0;
};
Door2Swing g_door2;

// D1b, STEP 3a (log only; rides on door_probe): how the game drives the swing. The DoorDI's first 0x800 bytes are copied at the start and
// every 0.1 s, and each float that ramped one way to 90 / 1.5708 / 1 / 0 is logged ([DOORPROBE2] RAMP); its physics before and after
// (BODY); then 3 s of the still door: is its xform changed again, and which of its words go on changing (STILL).
constexpr int kDoor3Words = 0x800 / 4;
float g_door3Mem[kDoor2Series][kDoor3Words];
bool  g_door3Ok[kDoor3Words / 64];       // per 256 bytes: readable in every copy
struct Door3Body { bool read = false; void* phys = nullptr; int type = -1; char cls[64] = ""; int bodies = -1; bool pose = false; float pos[3] = {}, quat[4] = {}; };
Door3Body g_door3Before;
struct Door3Still {
    void* obj = nullptr;
    int64_t q0 = 0;
    int   state = -1, ticks = 0, changed = 0, copies = 0;
    float last[12] = {}, biggest = 0.0f;
    float words[kDoor3Words] = {};
    unsigned short nChanged[kDoor3Words] = {};
};
Door3Still g_door3;

bool Door3Copy(const void* obj, int block, float* to)
{
    __try { memcpy(to, static_cast<const char*>(obj) + 256 * block, 256); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Door3Sample(const void* obj, int at)
{
    for (int b = 0; b < kDoor3Words / 64; ++b) {
        if (at == 0) { g_door3Ok[b] = true; }
        if (g_door3Ok[b] && !Door3Copy(obj, b, &g_door3Mem[at][64 * b])) { g_door3Ok[b] = false; }
    }
}
// The bind's current physics (+160, any type) and its type (slot 0), as bodygrab.cpp reads them. The bodies only of a type 4 (single) one:
// +248 the count, +272 body i are proven for that class (bodygrab.cpp, bg54) and for no other a door may have.
bool Door3PhysRead(void* obj, Door3Body* o)
{
    using Fn = void* (*)(void*);
    using IntFn = int (*)(void*);
    using AtFn = void* (*)(void*, unsigned);
    using RefFn = const float* (*)(const void*);
    static const HMODULE en = GetModuleHandleA("engine_x64_rwdi.dll");
    static const RefFn pos = en ? reinterpret_cast<RefFn>(GetProcAddress(en, "?GetPosition@IPhBody@@QEBAAEBVvec3@@XZ")) : nullptr;
    static const RefFn quat = en ? reinterpret_cast<RefFn>(GetProcAddress(en, "?GetQuaternion@IPhBody@@QEBAAEBVquat@@XZ")) : nullptr;
    __try {
        void* bind = g_physBind(static_cast<char*>(obj) + kCtlObjOff);
        if (!bind) { return true; }
        o->phys = reinterpret_cast<Fn>((*reinterpret_cast<const uintptr_t* const*>(bind))[160 / 8])(bind);
        if (!o->phys) { return true; }
        const uintptr_t* vt = *reinterpret_cast<const uintptr_t* const*>(o->phys);
        o->type = reinterpret_cast<IntFn>(vt[0])(o->phys);
        if (o->type != kPhysTypeDynamic) { return true; }
        o->bodies = reinterpret_cast<IntFn>(vt[248 / 8])(o->phys);
        if (o->bodies < 1 || o->bodies > 64 || !pos || !quat) { return true; }
        const void* body = reinterpret_cast<AtFn>(vt[272 / 8])(o->phys, 0);
        const float *p = body ? pos(body) : nullptr, *q = body ? quat(body) : nullptr;
        if (!p || !q) { return true; }
        memcpy(o->pos, p, sizeof(o->pos));
        memcpy(o->quat, q, sizeof(o->quat));
        o->pose = true;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
Door3Body Door3Phys(void* obj)
{
    Door3Body o;
    o.read = g_physBind && Door3PhysRead(obj, &o);
    if (o.phys) { RttiClassNameOf(reinterpret_cast<uintptr_t>(o.phys), o.cls, sizeof(o.cls)); }
    return o;
}
void Door3Report(const Door2Swing& w, int64_t now)
{
    int ramps = 0, unread = 0;
    for (int b = 0; b < kDoor3Words / 64; ++b) { unread += g_door3Ok[b] ? 0 : 1; }
    for (int i = 0; i < kDoor3Words; ++i) {
        if (!g_door3Ok[i / 64]) { continue; }
        float v[kDoor2Series];
        for (int k = 0; k < w.nSeries; ++k) { v[k] = g_door3Mem[k][i]; }
        const char* to = doorlogic::RampTo(v, w.nSeries);
        if (!to || ++ramps > 16) { continue; }
        char ser[kDoor2Series * 10 + 8] = "";
        size_t len = 0;
        for (int k = 0; k < w.nSeries && len + 12 < sizeof(ser); ++k) {
            const int n = _snprintf_s(ser + len, sizeof(ser) - len, _TRUNCATE, k ? " %.3f" : "%.3f", v[k]);
            if (n < 0) { break; }
            len += static_cast<size_t>(n);
        }
        // [PROBE: DOORPROBE2] gate=door_probe  site=HEADSET  log-only=yes
        LOG("lidhand: [DOORPROBE2] RAMP door %p +0x%X goes to %s, every 0.1 s: %s", w.obj, 4 * i, to, ser);
    }
    const Door3Body a = g_door3Before, b = Door3Phys(w.obj);
    float turned = 0.0f, moved = 0.0f;
    if (a.pose && b.pose) {
        float d = 0.0f;
        for (int k = 0; k < 4; ++k) { d += a.quat[k] * b.quat[k]; }
        turned = 2.0f * std::acos(std::fmin(1.0f, std::fabs(d))) * 57.2957795f;
        moved = std::sqrt((b.pos[0] - a.pos[0]) * (b.pos[0] - a.pos[0]) + (b.pos[1] - a.pos[1]) * (b.pos[1] - a.pos[1]) + (b.pos[2] - a.pos[2]) * (b.pos[2] - a.pos[2]));
    }
    // [PROBE: DOORPROBE2] gate=door_probe  site=HEADSET  log-only=yes
    LOG("lidhand: [DOORPROBE2] BODY door %p: %d words ramped (%d of 8 blocks unread) | physics before %s%p type %d %s, after %s%p type %d %s | %d bodies, body 0 %s: "
        "turned %.1f deg, moved %.3f m, (%.3f, %.3f, %.3f) -> (%.3f, %.3f, %.3f)", w.obj, ramps, unread, a.read ? "" : "UNREAD ", a.phys, a.type, a.cls, b.read ? "" : "UNREAD ",
        b.phys, b.type, b.cls, b.bodies, a.pose && b.pose ? "read" : "not read (only a type 4 is asked)", turned, moved, a.pos[0], a.pos[1], a.pos[2], b.pos[0], b.pos[1], b.pos[2]);
    g_door3 = Door3Still{};
    g_door3.obj = w.obj;
    g_door3.q0 = now;
    g_door3.state = w.stateNow;
    memcpy(g_door3.last, w.now[0], sizeof(g_door3.last));
}
void Door3StillTick(int64_t now, int64_t freq)
{
    Door3Still& s = g_door3;
    if (!s.obj) { return; }
    if (!IsVt(s.obj, g_vtDoor)) { s.obj = nullptr; return; }   // gone: no report
    const double t = static_cast<double>(now - s.q0) / static_cast<double>(freq);
    const bool moving = State(s.obj) != s.state;
    float X[12];
    if (!moving && SafeGetXform(s.obj, X)) {
        ++s.ticks;
        if (memcmp(X, s.last, sizeof(X)) != 0) {
            ++s.changed;
            for (int i = 0; i < 12; ++i) { s.biggest = std::fmax(s.biggest, std::fabs(X[i] - s.last[i])); }
            memcpy(s.last, X, sizeof(X));
        }
    }
    if (!moving && t >= 0.1 * s.copies) {
        float m[64];
        for (int b = 0; b < kDoor3Words / 64; ++b) {
            if (!g_door3Ok[b] || !Door3Copy(s.obj, b, m)) { continue; }
            for (int i = 0; i < 64; ++i) { if (s.copies && memcmp(&m[i], &s.words[64 * b + i], 4) != 0) { ++s.nChanged[64 * b + i]; } }
            memcpy(&s.words[64 * b], m, sizeof(m));
        }
        ++s.copies;
    }
    if (t < 3.0 && !moving) { return; }
    char busy[256] = "";
    size_t len = 0;
    int n = 0;
    for (int i = 0; i < kDoor3Words; ++i) {
        if (!s.nChanged[i] || ++n > 12) { continue; }
        const int k = _snprintf_s(busy + len, sizeof(busy) - len, _TRUNCATE, " +0x%X x%d", 4 * i, s.nChanged[i]);
        if (k > 0) { len += static_cast<size_t>(k); }
    }
    // [PROBE: DOORPROBE2] gate=door_probe  site=HEADSET  log-only=yes
    LOG("lidhand: [DOORPROBE2] STILL door %p: %.1f s after the swing%s | its xform changed on %d of %d updates (by %.5f at most; a rewrite of the SAME values cannot be "
        "seen) | %d of its words go on changing:%s", s.obj, t, moving ? ", cut short by a new state" : "", s.changed, s.ticks, s.biggest, n, n ? busy : " none");
    s.obj = nullptr;
}
int        g_door2Done = 0;
void*      g_door2Obj[kDoorProbeRing] = {};
int        g_door2State[kDoorProbeRing] = {};

// matrix k of a door: 0 = the object's world xform, 1.. = part k-1's world matrix
bool Door2Read(void* obj, int k, float out[12])
{
    if (k == 0) { return SafeGetXform(obj, out); }
    __try {
        const float* m = g_getWorldElem(obj, k - 1);
        if (!m) { return false; }
        memcpy(out, m, 12 * sizeof(float));
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void Door2Report(Door2Swing& w, double secs)
{
    char mesh[96] = "(name not read)";
    if (g_getMeshName) { SafeMeshName(w.obj, mesh, sizeof(mesh)); }
    ++g_door2Done;
    // [PROBE: DOORPROBE2] gate=door_probe  site=HEADSET  log-only=yes
    LOG("lidhand: [DOORPROBE2] SWING door %p mesh '%s' | state %d -> %d (%d changes) | sampled %.2f s | %d of 24 swings", w.obj, mesh,
        w.state0, w.stateNow, w.changes, secs, g_door2Done);
    int movers = 0;
    for (int k = 0; k <= w.nParts; ++k) {
        if (!w.ok[k]) { continue; }
        const float* a = w.start[k];
        const float* b = w.now[k];
        const float ang = Door2Angle(a, b);
        const float dx = b[3] - a[3], dy = b[7] - a[7], dz = b[11] - a[11];
        const float mv = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (ang < 1.0f && mv < 0.005f) { continue; }
        ++movers;
        float u[3] = {}, c[3] = {}, slide = 0.0f;
        const bool lineOk = ang >= 1.0f && Door2Line(a, b, u, c, &slide);
        // in the door's START frame (the object's start xform): axis = R0^T u, point = R0^T (c - p0)
        const float* s0 = w.ok[0] ? w.start[0] : a;
        float ul[3], cl[3];
        const float dc[3] = { c[0] - s0[3], c[1] - s0[7], c[2] - s0[11] };
        for (int j = 0; j < 3; ++j) {
            ul[j] = s0[j] * u[0] + s0[4 + j] * u[1] + s0[8 + j] * u[2];
            cl[j] = s0[j] * dc[0] + s0[4 + j] * dc[1] + s0[8 + j] * dc[2];
        }
        char ser[kDoor2Series * 8 + 8] = "";
        size_t len = 0;
        for (int i = 0; i < w.nSeries && len + 8 < sizeof(ser); ++i) {
            len += static_cast<size_t>(_snprintf_s(ser + len, sizeof(ser) - len, _TRUNCATE, i ? " %.0f" : "%.0f", w.series[k][i]));
        }
        char who[32];
        if (k == 0) { strcpy_s(who, "the whole object"); } else { _snprintf_s(who, sizeof(who), _TRUNCATE, "part %d", k - 1); }
        // [PROBE: DOORPROBE2] gate=door_probe  site=HEADSET  log-only=yes
        LOG("lidhand: [DOORPROBE2] HINGE door %p %s: turned %.1f deg, origin moved %.3f m | %s world axis (%.3f, %.3f, %.3f) through "
            "(%.3f, %.3f, %.3f), slide %.3f m | in the door's start frame: axis (%.3f, %.3f, %.3f) through (%.3f, %.3f, %.3f) | deg every "
            "0.1 s: %s", w.obj, who, ang, mv, lineOk ? "line" : "NO LINE (turned too little)", u[0], u[1], u[2], c[0], c[1], c[2], slide,
            ul[0], ul[1], ul[2], cl[0], cl[1], cl[2], ser);
    }
    if (!movers) {
        // [PROBE: DOORPROBE2] gate=door_probe  site=HEADSET  log-only=yes
        LOG("lidhand: [DOORPROBE2] NOTHING MOVED door %p: the object and its %d parts kept their matrices (under 1 deg, under 5 mm) - "
            "the game moved something we do not read", w.obj, w.nParts);
    }
}

}  // namespace

// every game tick: watch the seen doors' states; sample one swing at a time
void DoorProbe2Tick()
{
    if (!DoorProbe || !g_vtDoor || (g_door2Done >= 24 && !g_door3.obj)) { return; }
    static int64_t s_f = 0;
    if (!s_f) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); s_f = f.QuadPart; }
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    Door2Swing& w = g_door2;
    Door3StillTick(q.QuadPart, s_f);
    for (int k = 0; k < kDoorProbeRing; ++k) {
        void* obj = g_doorSeen[k];
        if (!obj || !IsVt(obj, g_vtDoor)) { g_door2Obj[k] = nullptr; continue; }
        const int st = State(obj);
        if (g_door2Obj[k] != obj) { g_door2Obj[k] = obj; g_door2State[k] = st; continue; }
        if (st == g_door2State[k]) { continue; }
        const int was = g_door2State[k];
        g_door2State[k] = st;
        if (w.obj == obj) { w.stateNow = st; ++w.changes; w.qLast = q.QuadPart; continue; }
        if (w.obj || g_door2Done >= 24) { continue; }   // one swing at a time
        // a new swing: the start matrices are this tick's (the state flips as the game starts the swing)
        w = Door2Swing{};
        w.obj = obj;
        w.state0 = was;
        w.stateNow = st;
        w.changes = 1;
        w.q0 = w.qLast = q.QuadPart;
        int nEl = 0;
        SafeElemNum(obj, &nEl);
        w.nParts = nEl < 0 ? 0 : nEl > kDoor2MaxParts ? kDoor2MaxParts : nEl;
        for (int m = 0; m <= w.nParts; ++m) {
            w.ok[m] = Door2Read(obj, m, w.start[m]);
            memcpy(w.now[m], w.start[m], sizeof(w.start[m]));
        }
        g_door3Before = Door3Phys(obj);
    }
    if (!w.obj) { return; }
    if (!IsVt(w.obj, g_vtDoor)) { w.obj = nullptr; return; }   // gone mid-swing: no report
    const double since0 = static_cast<double>(q.QuadPart - w.q0) / static_cast<double>(s_f);
    const double sinceLast = static_cast<double>(q.QuadPart - w.qLast) / static_cast<double>(s_f);
    for (int m = 0; m <= w.nParts; ++m) {
        if (w.ok[m] && !Door2Read(w.obj, m, w.now[m])) { w.ok[m] = false; }
    }
    while (w.nSeries < kDoor2Series && since0 >= 0.1 * w.nSeries) {
        for (int m = 0; m <= w.nParts; ++m) { w.series[m][w.nSeries] = w.ok[m] ? Door2Angle(w.start[m], w.now[m]) : -1.0f; }
        Door3Sample(w.obj, w.nSeries);
        ++w.nSeries;
    }
    if (sinceLast >= kDoor2QuietSec || since0 >= kDoor2MaxSec) {
        Door2Report(w, since0);
        Door3Report(w, q.QuadPart);
        w.obj = nullptr;
    }
}


// Q1's evidence: the game picked a container the hand does not handle in its state - the pick is LEFT to the game (X works). Once per
// object (32 objects at most), HUD thread.
void KeptPickSay(const char* what, void* obj, int state, const char* name)
{
    static void* s_said[32] = {};
    static LONG  s_n = 0;
    for (LONG k = 0; k < s_n; ++k) { if (s_said[k] == obj) { return; } }
    if (s_n >= 32) { return; }
    s_said[s_n++] = obj;
    char mesh[96] = "(name not read)";
    if (g_getMeshName) { SafeMeshName(obj, mesh, sizeof(mesh)); }
    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
    LOG("lidhand: [LIDHAND] PICK KEPT FOR X - the game picked %s %s %p (mesh '%s') in state %d (not closed): the hand has nothing to "
        "do with it, its prompt and X stay the game's (%ld of 32 objects logged)", what, name, obj, mesh, state, s_n);
}

// Q1's probe: every distinct object the game picks while lid_by_hand runs, once (64 at most): its class, mesh, state word and whether
// the hand withheld it. The keys' answer for test 7 - whatever the game offers X on is named here. HUD thread.
void PickSeenSay(void* pick, bool withheld)
{
    static void* s_said[64] = {};
    static LONG  s_n = 0;
    for (LONG k = 0; k < s_n; ++k) { if (s_said[k] == pick) { return; } }
    if (s_n >= 64) { return; }
    s_said[s_n++] = pick;
    char cls[96] = "(no RTTI)";
    RttiClassNameOf(reinterpret_cast<uintptr_t>(pick), cls, sizeof(cls));
    char mesh[96] = "(name not read)";
    if (g_getMeshName) { SafeMeshName(pick, mesh, sizeof(mesh)); }
    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=yes
    LOG("lidhand: [LIDHAND] PICK SEEN %p class %s mesh '%s' word +824 %d -> %s (%ld of 64 objects logged)", pick, cls, mesh, State(pick),
        withheld ? "WITHHELD (the hand handles it)" : "the game's (X works)", s_n);
}

bool LidHandOnNearby(void* player, void* const* gameData, unsigned gameCount, void* const* gazeData, unsigned gazeCount,
                     void** promptOut)
{
    COSTW("LidGather");
    if (promptOut) { *promptOut = nullptr; }
    if (!LidByHand || !Ready() || !player) { return false; }
    g_player = player;
    // THE STAMP, HUD side (trace 20261125_1610 v2): another level, or the level's next id going down (a renumber) -> every cached identity
    // is made again (one GetMeshName + row match each, as at session start). `player` is the live PlayerDI the game passed this call.
    {
        static uintptr_t s_level = 0;
        static int s_next = 0;
        uintptr_t lv = 0;
        int nx = 0;
        if (g_objId && LevelStamp(player, &lv, &nx)) {
            const lh::StampVerdict v = lh::StampChange(s_level, s_next, lv, nx);
            if (v != lh::StampVerdict::None) {
                for (IdCache& c : g_idc) { c = IdCache{}; }
                g_idcNext = 0;
                static LONG s_said = 0;
                if (InterlockedIncrement(&s_said) <= 8) {
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] ID STAMP (HUD) - %s (level %p -> %p, next id %d -> %d): the identity cache is cleared (%ld of 8 "
                        "logged)", v == lh::StampVerdict::Flush ? "another level" : "the level's ids were renumbered (next id went down)",
                        reinterpret_cast<void*>(s_level), reinterpret_cast<void*>(lv), s_next, nx, s_said);
                }
            }
            s_level = lv;
            s_next = nx;
        }
    }
    void* lids[kMaxPub]; int rows[kMaxPub]; int bones[kMaxPub]; float lbox[kMaxPub][6];
    void* items[kMaxPub]; float ibox[kMaxPub][6]; int ikind[kMaxPub];
    void* loots[kMaxPub]; float lootBox[kMaxPub][6];
    int nl = 0, ni = 0, nw = 0, nloot = 0;
    const unsigned total = gameCount + gazeCount;
    for (unsigned i = 0; i < total; ++i) {
        uintptr_t o = 0;
        if (i < gameCount) {
            if (!ReadPtr(reinterpret_cast<uintptr_t>(gameData) + 8 * i, &o) || !o) { continue; }
        } else {
            o = reinterpret_cast<uintptr_t>(gazeData[i - gameCount]);
            if (!o) { continue; }
        }
        void* obj = reinterpret_cast<void*>(o);
        bool dup = false;
        for (int k = 0; k < nl && !dup; ++k) { dup = lids[k] == obj; }
        for (int k = 0; k < ni && !dup; ++k) { dup = items[k] == obj; }
        for (int k = 0; k < nloot && !dup; ++k) { dup = loots[k] == obj; }
        if (dup) { continue; }
        if (IsVt(obj, g_vtContainer) && nl < kMaxPub) {
            // one published entry PER DOOR (trace 20261121_1549): same object + box, its own row / bone
            int dr[kMaxDoors], db[kMaxDoors];
            bool isLoot = false;
            int gid = -1;
            bool dyingNow = false;
            const bool gidOk = ObjIdentity(obj, &gid, &dyingNow);   // obj is live: the game's gather returned it this call
            const int nd = LidIdentity(obj, dr, db, &isLoot, gid, gidOk);
            float box[6];
            if (nd > 0 && SafeBox(obj, box)) {
                for (int d = 0; d < nd && nl < kMaxPub; ++d) {
                    lids[nl] = obj; rows[nl] = dr[d]; bones[nl] = db[d];
                    memcpy(lbox[nl], box, sizeof(box));
                    ++nl;
                }
            } else if (isLoot && nloot < kMaxPub && SafeBox(obj, lootBox[nloot])) {
                loots[nloot++] = obj;   // a purse (trace 20261121_2145): grip press = the game's open = the loot
            }
        } else if (ni < kMaxPub) {
            // a chest item, or a world item (trace 20261120_2210, INV-758): a DroppedItem / Flare, or a placed spawner (it IS the item)
            const int kind = ItemKindOf(obj, player);   // the shared rule (trace 20261221_1420 - the same expression, moved)
            if (kind >= 0 && SafeBox(obj, ibox[ni])) {
                items[ni] = obj; ikind[ni] = kind; ++ni;
                if (kind != static_cast<int>(lh::ItemKind::Chest)) { ++nw; }
            } else if (kind < 0) {
                DoorProbeOnGather(obj, player);   // D0: a door / an unclaimed trigger, once each (log only)
                // RUN CO1 diagnostic: the first 12 gathered triggers NO kind claims, by vtable + mesh - a canister of a class we do not
                // test (e.g. a derived GasTankObject) shows here. COST: one interlocked increment per unclaimed candidate after 12.
                static LONG s_u = 0;
                const LONG u = InterlockedIncrement(&s_u);
                if (u <= 12) {
                    uintptr_t vt = 0;
                    ReadPtr(o, &vt);
                    char mesh[96] = "(name not read)";
                    if (g_getMeshName) { SafeMeshName(obj, mesh, sizeof(mesh)); }
                    const HMODULE gdm = GetModuleHandleA("gamedll_x64_rwdi.dll");
                    const uintptr_t gb = reinterpret_cast<uintptr_t>(gdm);
                    // [PROBE: CARRYHAND] gate=lid_by_hand  site=FLAT  log-only=yes
                    LOG("lidhand: [CARRYHAND] UNCLAIMED %ld of 12: trigger %p vt +%llX mesh '%s' (not a lid / item / carriable class)", u,
                        obj, static_cast<unsigned long long>(vt && gb && vt > gb ? vt - gb : 0), mesh);
                }
            } else if (kind == static_cast<int>(lh::ItemKind::Carriable)) {
                static LONG s_b = 0;
                if (InterlockedIncrement(&s_b) <= 4) {
                    // [PROBE: CARRYHAND] gate=lid_by_hand  site=FLAT  log-only=yes
                    LOG("lidhand: [CARRYHAND] *** carriable %p NOT published: its box (GetExtentsInWorld) did not read *** (%ld of 4)", obj,
                        s_b);
                }
            }
        }
    }
    Publish(lids, rows, bones, lbox, nl, items, ibox, ikind, ni, loots, lootBox, nloot);
    static LONG s_first = 0;
    if (InterlockedIncrement(&s_first) == 1) {
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FIRST gather (logged unconditionally): %u game + %u gaze candidates -> %d lid(s) (one per door), %d "
            "item(s) (%d of them world items) | thread %lu", gameCount, gazeCount, nl, ni, nw, GetCurrentThreadId());
    }
    static LONG s_firstWorld = 0;
    if (nw > 0 && InterlockedIncrement(&s_firstWorld) == 1) {
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FIRST world item gathered: %d world item(s) among %d item(s) - the gather lists them (RESEARCH §14 (2))",
            nw, ni);
    }
    // the game's pick: a lid container or a carried item -> the caller writes the game's own NULL pick
    uintptr_t h = 0, pick = 0;
    const uintptr_t pl = reinterpret_cast<uintptr_t>(player);
    if (!ReadPtr(pl + 5272, &h) || !h || !ReadPtr(pl + 5280, &pick) || !pick) { return false; }
    bool nullIt = pick == reinterpret_cast<uintptr_t>(g_carried[0]) || pick == reinterpret_cast<uintptr_t>(g_carried[1]);
    const bool carried = nullIt;   // a carried item: nulled, but no prompt (trace 20261123_1200, Jay "Lids + purses")
    for (int k = 0; k < nl && !nullIt; ++k) {
        if (reinterpret_cast<uintptr_t>(lids[k]) != pick) { continue; }
        // A LOCKED lid container keeps the game's own prompt (trace 20261119_1135, Jay "Go ahead"): X runs the game's lockpick
        // (OnExecuteTrigger action 60 in state 10 -> +EF79F0); a successful pick sets state 2 (+A6E520) -> nulled again, the hand opens it.
        if (State(lids[k]) == kStateLocked) {
            static void* s_lockedSaid[4] = {};
            static LONG  s_lockedPass = 0;
            bool said = false;
            for (void* p : s_lockedSaid) { said = said || p == lids[k]; }
            if (!said && s_lockedPass < 4) {
                s_lockedSaid[s_lockedPass++] = lids[k];
                // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("lidhand: [LIDHAND] LOCKED - %s %p is locked (state 10): its prompt is left to the game (the lockpick); after a "
                    "successful pick it is closed (state 2) and opens by hand (%ld of 4 objects logged)",
                    RowObject(rows[k]), lids[k], s_lockedPass);
            }
            continue;
        }
        // Q1 (test 6 BLOCKER, Jay: "game breaking" - the school wardrobe's quest keys): the hand handles a lid container only while it is
        // CLOSED (state 2: the grab opens it). Once open its items are their own triggers; if the game still picks the OPENED container
        // (or one in any other state), the game has something left to do with it (a quest give) - its prompt and X stay the game's.
        if (State(lids[k]) != kStateClosed) {
            KeptPickSay("lid container", lids[k], State(lids[k]), RowObject(rows[k]));
            continue;
        }
        nullIt = true;
    }
    // a grip-loot container (a purse, trace 20261121_2145): hand only while CLOSED, as a lid (Q1) - the grip's open is the money
    // pickup; a locked or an opened one keeps the game's prompt
    for (int k = 0; k < nloot && !nullIt; ++k) {
        if (reinterpret_cast<uintptr_t>(loots[k]) != pick) { continue; }
        if (State(loots[k]) == kStateClosed) { nullIt = true; continue; }
        if (State(loots[k]) != kStateLocked) { KeptPickSay("grip-loot container", loots[k], State(loots[k]), "purse"); }
    }
    // a carriable the grip takes (trace 20261126_1815; Jay: "Stop working on carriables. Along with supressing RT throwing"): hand only,
    // as a lid - X has no target, so the game's carry (and its RT throw) never starts; its prompt goes to the HUD with the grip icon.
    bool carriablePick = false;
    for (int k = 0; k < ni && !nullIt; ++k) {
        nullIt = carriablePick = reinterpret_cast<uintptr_t>(items[k]) == pick &&
                                 lh::PickWithheldForItem(static_cast<lh::ItemKind>(ikind[k]));
    }
    PickSeenSay(reinterpret_cast<void*>(pick), nullIt);
    if (carriablePick && InterlockedIncrement(&g_nCarryNull) == 1) {
        // [PROBE: CARRYHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [CARRYHAND] FIRST CARRIABLE PICK WITHHELD - the game picked carriable %p: X has no target (no game carry, no RT "
            "throw), its prompt goes to the HUD with the grip icon", reinterpret_cast<void*>(pick));
    }
    if (nullIt && InterlockedIncrement(&g_nNull) == 1) {
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FIRST NULL PICK - the game picked %p (a lid container / a carried item / a carriable): its prompt and X are "
            "withheld, the game's interaction never starts for it", reinterpret_cast<void*>(pick));
    }
    // the lid / purse the null hid goes to the HUD prompt only (looting.cpp PickGetHook); a carried item gets none
    if (nullIt && !carried && promptOut) { *promptOut = reinterpret_cast<void*>(pick); }
    return nullIt;
}

// A 2-DOOR object (trace 20261121_1549, Jay: the other door "Stays shut"): the game's open pose moves BOTH doors, so every other door
// of L's object is held at its angle read NOW (before the execute), and gets `hold`. Shared by the open point and L1's open at the grab.
void HoldOtherDoors(int side, const LidState& L, const Snapshot& s, bool haveSnap, int* others, int* held)
{
    for (int k = 0; haveSnap && k < s.nl; ++k) {
        if (s.lid[k] != L.obj || s.row[k] == L.row) { continue; }
        ++*others;
        LidState tmp{}; tmp.obj = s.lid[k]; tmp.row = s.row[k]; tmp.bone = s.bone[k];
        float now = 0.0f;
        if (!LidNowDeg(tmp, &now)) { continue; }
        const int j = NewLidSlot(s.lid[k], s.row[k], s.bone[k]);
        if (j < 0) { continue; }
        LidState& O = g_lids[j];
        O.hold = true;
        if (g_hand[1 - side].lid != j) {   // the other hand drives it: leave its angle to that hand
            O.deg = lh::ClampLid(now, RowEnd(O.row));
            O.writing = true;
            O.gameClip = false;
            O.easing = false;
            O.checkHold = false;
        }
        ++*held;
    }
}

void LidHandTick()
{
    // the in-world prompt's game-thread half (trace 20261123_1356) - FIRST, before this feature's own gate (it has its own:
    // inworld_prompts=0 -> hide once, then one bool test).
    PromptQuadTick();
    // the Multithrow marks at depth (trace 20261210_1400) - right after the prompt, before this feature's own gate. Always on (no
    // switch, trace 20261210_1440).
    ThrowMarksTick();
    // the quest objective markers at depth (trace 20261210_1600) - right after the throw marks. No switch for the marker itself; none
    // of the three ticks reads another's state.
    ObjMarksTick();
    // the enemy visibility markers at depth (trace 20261210_1820) - right after the objective markers. No switch; reads no other
    // tick's state.
    VisMarksTick();
    // the fuse panels by hand (trace 20261204_1118) - SECOND, before this feature's own gate (fusehand has its own: lid_by_hand=0 -> one
    // bool test). Its inputs: an earlier poller's press (g_padOwned) and this file's own hand ownership (a lid / an item in the hand).
    {
        const bool padOwned[2] = { g_padOwned[0] != 0, g_padOwned[1] != 0 };
        // a hand holding a switch handle cannot take a fuse, and a hand holding a fuse cannot take a handle (trace 20261209_1435)
        const bool lidOwns[2] = { g_hand[0].lid >= 0 || g_hand[0].item != nullptr || SwitchHandHolding(0),
                                  g_hand[1].lid >= 0 || g_hand[1].item != nullptr || SwitchHandHolding(1) };
        FuseHandTick(padOwned, lidOwns);
        // the lever / safe-zone switch by hand (trace 20261209_1435) - THIRD, before this feature's own gate (its own: lid_by_hand=0 ->
        // one bool test)
        const bool swOwns[2] = { g_hand[0].lid >= 0 || g_hand[0].item != nullptr || FuseHandHolding(0),
                                 g_hand[1].lid >= 0 || g_hand[1].item != nullptr || FuseHandHolding(1) };
        SwitchHandTick(padOwned, swOwns);
    }
    COSTW("LidHand");   // this file's own part of the tick
    // D1 probe v2 (log only) - before this feature's gate, so lid_by_hand=0 still measures the doors (its own gate: door_probe)
    if (g_ready == 1) { DoorProbe2Tick(); }
    if (!LidByHand || g_ready != 1 || !g_player) {
        g_busy[0] = g_busy[1] = 0;
        g_zone[0] = g_zone[1] = 0;
        return;
    }
    Snapshot s;
    const bool haveSnap = ReadSnapshot(s);
    // A failed (torn) read leaves the counts copied: every use below is behind haveSnap; the grip throw's catch take enters the grab
    // block without a snapshot (plan 2026-12-11 Task 7), so it must read as EMPTY then.
    if (!haveSnap) { s.nl = s.ni = s.nloot = 0; }
    // THE INSTANCE CHECK (trace 20261125_1610 v2) - before ANY use of a remembered slot this tick. A container is deleted when no reference
    // object is within 11 m (or none exists: the PlayerDI is replaced at a sleep / an outfit change) and a new one can be built into the
    // freed block at the same address (ENGINE_ARCHITECTURE "Game-object LIFETIME"). Serial with those deletes: both run in CLevel::Frame's
    // post-update loop (LevelDI slot 129 / our HookTail). COST: one stamp (3 reads) + three export calls per slot with an object.
    {
        auto letGo = [](int k, const char* why) {
            for (int side = 0; side < 2; ++side) {
                HandState& H = g_hand[side];
                if (H.lid != k) { continue; }
                H.lid = -1;    // FreeRelease is NOT called: it reads and writes the object, which may be gone
                H.free = false;
                // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("lidhand: [LIDHAND] RELEASE %s hand's lid %s - %s (the instance check; nothing written to it)", kSideName[side],
                    RowObject(g_lids[k].row), why);
            }
        };
        static uintptr_t s_level = 0;
        static int s_next = 0;
        bool rekey = false;
        uintptr_t lv = 0;
        int nx = 0;
        // the PlayerDI (the rig's captured model IS it: roomscale.cpp:5's PlayerDI == the rig's model in the tester's log); null while the
        // game replaces the player - the stamp is then simply not read this tick
        void* const pl = const_cast<void*>(BoneProbeCapturedModel());
        // No stamp this tick (no player) -> no rekey: a changed id is then dropped. Deliberate - deferring it would keep writing into
        // what may be a different object (the defect this fixes); the cost is a renumber inside a player swap dropping live lids once.
        if (g_objId && pl && LevelStamp(pl, &lv, &nx)) {
            const lh::StampVerdict v = lh::StampChange(s_level, s_next, lv, nx);
            if (v != lh::StampVerdict::None) {
                static LONG s_said = 0;
                if (InterlockedIncrement(&s_said) <= 8) {
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] ID STAMP (tick) - %s (level %p -> %p, next id %d -> %d): %s (%ld of 8 logged)",
                        v == lh::StampVerdict::Flush ? "another level" : "the level's ids were renumbered (next id went down)",
                        reinterpret_cast<void*>(s_level), reinterpret_cast<void*>(lv), s_next, nx,
                        v == lh::StampVerdict::Flush ? "every remembered lid is forgotten" : "every live lid adopts its new id", s_said);
                }
            }
            if (v == lh::StampVerdict::Flush) {
                for (int k = 0; k < kMaxLids; ++k) {
                    if (!g_lids[k].obj) { continue; }
                    letGo(k, "another level");
                    g_lids[k] = LidState{};
                }
            }
            rekey = v == lh::StampVerdict::Rekey;
            s_level = lv;
            s_next = nx;
        }
        for (int k = 0; k < kMaxLids; ++k) {
            LidState& L = g_lids[k];
            if (!L.obj) { continue; }
            int idNow = -1;
            bool dying = false;
            const bool readOk = ObjIdentity(L.obj, &idNow, &dying);
            const lh::SlotVerdict v = lh::CheckSlot(L.gidOk, L.gid, readOk, idNow, dying, rekey);
            if (v == lh::SlotVerdict::Rekey) {
                L.gid = idNow;
                L.gidOk = true;
            } else if (v == lh::SlotVerdict::Drop) {
                const LONG n = InterlockedIncrement(&g_nStaleSlot);
                const bool owned = g_hand[0].lid == k || g_hand[1].lid == k;
                if (n <= 16) {
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] STALE LID SLOT - %s %p: %s (slot id %d, object id now %d)%s - forgotten, nothing written to it "
                        "(%ld of 16 logged)", RowObject(L.row), L.obj,
                        dying ? "the object is being / has been destroyed" : "a DIFFERENT object lives at this address now",
                        L.gidOk ? L.gid : -1, idNow, owned ? " | a hand held it - it lets go" : "", n);
                }
                letGo(k, dying ? "the container is being destroyed" : "a different container lives at its address now");
                L = LidState{};
            }
        }
    }
    // THE HELD DOORS (trace 20261121_1631, Jay CL1b: "after opening it I'm unable to open the other"): an OPENED container leaves the
    // game's gathered triggers, so none of its doors is published. A 2-door object's doors carry `hold` after its open - they join this
    // tick's local list (never g_pub*) while the object is still a ComplexContainer, so a hand can grab them. 1-door lids never get hold.
    int nHeldAdded = 0;
    for (int k = 0; haveSnap && k < kMaxLids && s.nl < kMaxPub; ++k) {
        const LidState& L = g_lids[k];
        if (!L.obj || !L.hold || !IsVt(L.obj, g_vtContainer)) { continue; }
        bool dup = false;
        for (int i = 0; i < s.nl && !dup; ++i) { dup = s.lid[i] == L.obj && s.row[i] == L.row; }
        if (dup || !SafeBox(L.obj, s.lbox[s.nl])) { continue; }
        s.lid[s.nl] = L.obj; s.row[s.nl] = L.row; s.bone[s.nl] = L.bone;
        ++s.nl;
        ++nHeldAdded;
    }
    static LONG s_heldSaid = 0;
    if (nHeldAdded > 0 && InterlockedIncrement(&s_heldSaid) == 1) {
        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [LIDHAND] FIRST HELD DOORS joined the grab list (logged once): %d door(s) of an opened 2-door object - the game no "
            "longer gathers it, the hand can still grab them", nHeldAdded);
    }
    void* body = const_cast<void*>(BoneProbeCapturedModel());
    // each published lid's far edge in world, ONCE per tick (both hands read it): parent world . the bone's CURRENT local . edge
    float edgeA[kMaxPub][3], edgeB[kMaxPub][3];
    bool haveEdge[kMaxPub] = {};
    // a FREE LIFT row (trace 20261122_1830): its rim RING in world (centre, normal, radius) - the grab zone is the ring, not the edge
    float ringC[kMaxPub][3] = {}, ringN[kMaxPub][3] = {}, ringR[kMaxPub] = {};
    bool haveRing[kMaxPub] = {};
    for (int i = 0; haveSnap && i < s.nl; ++i) {
        float cur[12], pw[12];
        if (SafeLocal(s.lid[i], s.bone[i], cur) && SafeParentWorld(s.lid[i], s.bone[i], pw)) {
            lh::EdgeWorld(pw, cur, RowEdge(s.row[i]), edgeA[i], edgeB[i]);
            haveEdge[i] = true;
            const int ri = FreeRim(s.row[i]);
            if (ri >= 0) {
                float Wb[12];
                lh::Compose34(pw, cur, Wb);
                MulPoint(Wb, kLidRims[ri].centre, ringC[i]);
                MulRot(Wb, kLidRims[ri].normal, ringN[i]);
                ringR[i] = kLidRims[ri].radius;
                haveRing[i] = true;
            }
        }
    }
    // the hand's distance to published lid i's grab zone: the ring for a free row, else the far edge (-1 = not read)
    auto zoneDist = [&](int i, const float q[3]) -> float {
        if (haveRing[i]) { return lh::RingDist(ringC[i], ringN[i], ringR[i], q); }
        return haveEdge[i] ? lh::SegDist(edgeA[i], edgeB[i], q) : -1.0f;
    };
    // F5a, THE GUN THROW (trace 20261211_1656): decided before the catch (its record is read by PromoteTake / CatchTick, later ticks).
    GunThrowTick();
    // THE LANDING DETOUR's INSTALL (fix list F1c, trace 20261211_1420; moved here from CatchTick by trace 20261221_1000): every tick with
    // lid_by_hand on - its detour clears the game's 3 s take refusal on a weapon the player threw once it lands. One load once live.
    WeaponCatchLandProbeTick();
    // THE GRIP THROW's CATCH (plan 2026-12-11 Task 7, trace 20261211_1500): decided before the hands, taken by them below this tick.
    CatchTick();
    // (upstream 1.2.5 calls its own GravGloveTick() here. Ours runs from RegripTick and names a loot pull through LidHandGloveTake.)
    // WEAPONS DH1: the doors near the hands (their state is read once for both)
    DoorInfo* doors[4] = {};
    int nDoors = 0;
    const ULONGLONG doorNow = GetTickCount64();
    const bool doorsOn = DoorGripOpen && g_vtDoor;
    if (doorsOn) {
        float hands[2][3] = {};
        const bool have[2] = { HandWorldPos(0, hands[0]), HandWorldPos(1, hands[1]) };
        nDoors = DoorNearTick(hands, have, doorNow, doors);
    }
    for (int side = 0; side < 2; ++side) {
        HandState& H = g_hand[side];
        float sq = 0.0f;
        const bool down = GetControllerSqueeze(side == 0 ? kRightHand : kLeftHand, sq) && sq >= kGrip;
        // a press a fuse took this tick (or a fuse in this hand) is not a lid / item press (trace 20261204_1118)
        const bool edge = down && !H.prevDown && !FuseHandHolding(side) && !SwitchHandHolding(side);
        H.prevDown = down;
        float hw[3];
        const bool haveHand = HandWorldPos(side, hw);
        if (edge && haveHand) { DoorProbeGrip(side, hw); }   // D0: log only
        if (doorsOn) { DoorHandTick(side, haveHand, hw, down, FuseHandHolding(side) || SwitchHandHolding(side) || H.lid >= 0, doors, nDoors, doorNow); }
        bool isNear = false;   // (not `near`: windows.h defines near / far as empty macros)
        bool inZone = false;   // g_zone[side] at the end of this tick (trace 20261119_1215: the hip holsters yield to it)
        // ---- a carried item ----
        if (H.item) {
            // a carriable's hand history (trace 20261126_1500): the rig's game-world grip + its QPC, BEFORE the release test so the
            // let-go tick's own sample is in it. COST: one seqlock read per carrying hand per tick (the same read HandWorldPos makes).
            if (H.kind == lh::ItemKind::Carriable) {
                float gp[3], gr[9];
                long long gq = 0;
                if (RigGripWorldRead(side, gp, gr, &gq) && gq) { H.hist.Push(QpcMs(gq), throwable::Vec3{ gp[0], gp[1], gp[2] }); }
            }
            // a chest item is lost with its container's open state / its hook; a world item when the engine no longer returns it by
            // its id (destroyed - e.g. the 80-dropped-item cap) or it left the holder (trace 20261120_2210; INV-663: no read of it then)
            bool lost = H.kind == lh::ItemKind::Chest
                ? (!IsVt(H.itemOwner, g_vtContainer) || State(H.itemOwner) != kStateOpened || !HandCarryStillOn(H.carry))
                : HandCarryObjectGone(H.carry, g_player);
            // A CARRIABLE (final review finding 3): also lost while being destroyed; a LIVE one that has exploded (ExplodingObject +1008,
            // its explosion +A9E720 does not destroy it) is let go where it is, physics on, no credit / velocity. The object's own
            // fields are read only once the engine still returns it by its id (not lost).
            bool explodedLive = false;
            if (H.kind == lh::ItemKind::Carriable) {
                int gid = -1;
                bool dying = false, exploded = false;
                if (!lost) {
                    ObjIdentity(H.item, &gid, &dying);
                    unsigned char ex = 0;
                    exploded = !dying && IsVt(H.item, g_vtExploding) &&
                               SafeReadByte(reinterpret_cast<uintptr_t>(H.item) + kExplodedFlagOff, &ex) && ex != 0;
                }
                const lh::CarryLost v = lh::CarriableLostVerdict(lost, dying, exploded);
                lost = v == lh::CarryLost::Forget;
                explodedLive = v == lh::CarryLost::DetachLive;
            }
            const bool useReq = InterlockedExchange(&g_useReq[side], 0) != 0;
            if (lost) {
                ReleaseItem(side, true);
            } else if (explodedLive || !down) {
                ReleaseItem(side, false, explodedLive);
            } else if (useReq && H.kind != lh::ItemKind::Carriable) {
                ReleaseItem(side, false, false, false, false, false, true);
            } else if (H.caught) {
                // the grip throw's catch: the caught weapon is drawn once the game's take accepts it - the right hand's as before; the
                // LEFT hand's too (step 2, trace 20261211_1530: drawn in the left hand when it is a one-handed melee, PromoteTake)
                TryPromote(side, false);
            }
            isNear = H.item != nullptr;
            inZone = isNear;
            // Still carried: its root-level elements at the DRAWN hand's grip socket (trace 20261120_2000). LidHandTick runs after
            // SolveArmIk published this frame's hand and after ItemCtlPlace (boneblend.cpp HookTail). COST: one seqlock read + up to
            // kMaxPlaced 3x4 products and engine writes per carrying hand per tick.
            if (H.item && H.placeN > 0) {
                float D0[12], D[12];
                bool okAll = RigDrawnHolderRead(side, D0);
                if (okAll) { Mul34(D0, H.rel, D); }   // the approved grip's item frame (identity rel = today's placement; trace 20261120_2057)
                // THE GRAVITY GLOVES' FLIGHT (trace 20261221_1420): from where the item lay (W0) to this placement over gloveMs, eased;
                // u >= 1 ends it and every later tick is exactly today's placement.
                float u = 1.0f;
                if (H.gloveFly) {
                    LARGE_INTEGER gq;
                    QueryPerformanceCounter(&gq);
                    const double el = QpcMs(gq.QuadPart) - QpcMs(H.gloveQpc0);
                    u = H.gloveMs > 0.0 ? static_cast<float>(el / H.gloveMs) : 1.0f;
                    if (u >= 1.0f) { H.gloveFly = false; u = 1.0f; }
                }
                const float ue = gglove::EaseSmooth(u);
                for (int k = 0; okAll && k < H.placeN; ++k) {
                    float W[12];
                    Mul34(D, H.placeLocal[k], W);
                    if (ue < 1.0f && k < H.gloveN && H.gloveElem[k] == H.placeElem[k]) {
                        float Wb[12];
                        gglove::BlendRigid34(H.gloveW0[k], W, ue, Wb);
                        memcpy(W, Wb, sizeof(W));
                    }
                    okAll = SafeSetWorld(H.item, H.placeElem[k], W);
                }
                if (!okAll && !H.placeSaidFail) {
                    H.placeSaidFail = true;
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] PLACE REFUSED (first this carry) - %s hand's item %p: %s - it rides the holder this tick",
                        kSideName[side], H.item, RigDrawnHolderRead(side, D) ? "an element write faulted" : "no drawn hand pose (the "
                        "arm not solving, or the holder local not latched)");
                }
            }
        }
        // ---- an owned FREE LIFT lid (trace 20261122_1830): the cover rides the drawn holder; the let-go decides open / back on ----
        if (H.lid >= 0 && H.free) {
            LidState& L = g_lids[H.lid];
            const bool alive = IsVt(L.obj, g_vtContainer);
            if (!down || !alive || !haveHand) {
                FreeRelease(side, H.lid, !down ? "grip opened" : !haveHand ? "no hand pose" : "the container is gone", alive);
            } else {
                float D[12], pw[12];
                if (RigDrawnHolderRead(side, D) && SafeParentWorld(L.obj, L.bone, pw)) {
                    float W[12], pwi[12], loc[12];
                    lh::Compose34(D, H.freeRel, W);
                    lh::InvRigid34(pw, pwi);
                    lh::Compose34(pwi, W, loc);
                    SafeSetLocal(L.obj, L.bone, loc);
                } else if (!H.freeSaidNoHolder) {
                    H.freeSaidNoHolder = true;
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] FREE LIFT %s hand: no drawn hand pose / parent world this tick - the cover holds where it is "
                        "(logged once per carry)", kSideName[side]);
                }
                isNear = true;
                inZone = true;
            }
        } else
        // ---- an owned lid ----
        if (H.lid >= 0) {
            LidState& L = g_lids[H.lid];
            float pivotW[3], axisW[3];
            if (!down || !IsVt(L.obj, g_vtContainer) || !haveHand || !HingeWorld(L, pivotW, axisW)) {
                // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("lidhand: [LIDHAND] RELEASE %s hand's lid %s at %.1f %s (%s)", kSideName[side], RowObject(L.row), L.deg,
                    RowUnit(L.row), !down ? "grip opened" : !haveHand ? "no hand pose" : "the container is gone");
                if (L.grabOpened) {
                    // [PROBE: LIDHAND] gate=lid_open_at_grab  site=HEADSET  log-only=yes - L1's evidence: the hand kept the lid from the
                    // grab to here (no let-go at the open point); "past the open point yes" = its loot was reachable by hand
                    LOG("lidhand: [LIDHAND] OPEN AT GRAB RELEASE %s hand: %s %p held from the grab, widest %.1f %s, let go at %.1f "
                        "(open point %.1f: past it %s) | state %d", kSideName[side], RowObject(L.row), L.obj, L.grabMaxDeg,
                        RowUnit(L.row), L.deg, LidOpenFrac * RowOpenBase(L.row),
                        L.grabMaxDeg >= LidOpenFrac * RowOpenBase(L.row) ? "yes" : "no", State(L.obj));
                    L.grabOpened = false;
                }
                H.lid = -1;
            } else {
                const float openDeg = RowOpenBase(L.row);
                const float prev = L.deg;
                float deg = 0.0f;
                float pwc[12];
                if (IsClipRow(L.row) && ClipSmoothed(L.row)) {
                    // the BASKET cover (trace 20261121_2225): the chosen frame sticks to its stretch of the looping path, and the written
                    // frame eases toward it over kClipEaseS (QPC dt; the first tick after the grab does not move)
                    const float target = SafeParentWorld(L.obj, L.bone, pwc)
                        ? lh::ClipNearestT(ClipFramesOf(L.row), ClipRow(L.row).nFrames, pwc, H.clipG, hw, H.clipT, kClipWindowFrames,
                                           kClipStickMPerFrame)
                        : H.clipT;
                    static LONGLONG s_qf = 0;
                    if (!s_qf) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); s_qf = f.QuadPart; }
                    LARGE_INTEGER q;
                    QueryPerformanceCounter(&q);
                    const float dt = H.clipQpc ? static_cast<float>(static_cast<double>(q.QuadPart - H.clipQpc) / static_cast<double>(s_qf)) : 0.0f;
                    H.clipQpc = q.QuadPart;
                    H.clipT = lh::ClipEase(H.clipT, target, dt, kClipEaseS);
                    deg = H.clipT;
                } else if (IsClipRow(L.row)) {
                    // a CLIP row (trace 20261121_2145): the clip frame whose grab point is nearest the hand, within 6 frames of now
                    deg = SafeParentWorld(L.obj, L.bone, pwc)
                        ? lh::ClipNearestT(ClipFramesOf(L.row), ClipRow(L.row).nFrames, pwc, H.clipG, hw, L.deg, kClipWindowFrames)
                        : L.deg;
                } else {
                    deg = lh::ClampLid(H.lidAtGrab + lh::HandAngleDeg(pivotW, axisW, H.grabW, hw), openDeg);
                }
                WriteLid(L, deg);
                if (L.grabOpened && deg > L.grabMaxDeg) { L.grabMaxDeg = deg; }
                isNear = true;
                inZone = true;
                if (lh::CrossesOpenPoint(prev, deg, openDeg, LidOpenFrac) && State(L.obj) == kStateClosed) {
                    // A 2-DOOR object (trace 20261121_1549, Jay: the other door "Stays shut"): see HoldOtherDoors
                    int others = 0, held = 0;
                    HoldOtherDoors(side, L, s, haveSnap, &others, &held);
                    if (others > 0) { L.hold = true; }
                    const bool ok = SafeExecute(g_player, L.obj);
                    const int st = State(L.obj);
                    InterlockedIncrement(&g_nOpen);
                    // trace 20261119_1310 (RUN LH7: "It'll open to X height, then close and do the games open animation again"): the
                    // execute's setter plays the lid's Open stage FROM ITS START; jump it to its END pose and ease ours there instead.
                    int key = -1;
                    const bool jumped = ok && st == kStateOpened && SafeOpenJump(L.obj, &key);
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] OPEN CALL %s %p at %.1f %s (open point %.1f): the game's own execute (+B9B930, action 6) %s"
                        " -> state %d (want 1) | open jump (stage key %d): %s - the hand lets go | other doors %d, held shut %d%s",
                        RowObject(L.row), L.obj, deg, RowUnit(L.row), LidOpenFrac * openDeg, ok ? "called" : "*** FAULTED ***", st, key,
                        jumped ? "the game's pose JUMPED to open, ours eases there from the hand's angle"
                        : !g_playStage ? "OFF (see READY) - the game's clip plays from its start"
                        : st != kStateOpened ? "not tried (state is not 1)"
                        : "*** REFUSED / FAULTED (no stage key or the call faulted) *** - the game's clip plays from its start",
                        others, held, others > held ? " *** NOT ALL HELD (angle unread / no free slot) - the game's pose shows on the rest ***"
                        : !haveSnap ? " (no snapshot this tick - siblings not checked)" : "");
                    if (jumped) {
                        L.easing = true;
                        L.easeFrom = deg;
                        LARGE_INTEGER q;
                        QueryPerformanceCounter(&q);
                        L.easeT0 = q.QuadPart;
                        L.writing = true;
                        L.gameClip = false;
                    } else {
                        L.gameClip = true;
                        L.writing = false;
                    }
                    H.lid = -1;
                }
            }
        }
        // ---- THE GRIP THROW's CATCH, the pass (plan 2026-12-11 Task 7; spec G6): the right hand's press on the LEFT hand's caught weapon
        // takes it from there and draws it - the same take + select as the right catch. This press then grabs nothing else.
        bool passed = false;
        if (side == 0 && edge && !g_padOwned[0] && H.lid < 0 && !H.item && haveHand && g_hand[1].item && g_hand[1].caught) {
            float pb[6];
            if (SafeBox(g_hand[1].item, pb) && looting::BoxDist(pb, hw) <= LootReachM) {
                passed = true;
                TryPromote(1, true);
            }
        }
        // ---- a new grab: an item first (it lies in an open container), else a lid ----
        if (edge && H.lid < 0 && !H.item && (!haveHand || !haveSnap)) {
            static LONG s_q = 0;
            if (InterlockedIncrement(&s_q) <= 4) {
                // [PROBE: CARRYHAND] gate=lid_by_hand  site=HEADSET  log-only=yes
                LOG("lidhand: [CARRYHAND] PRESS (%s hand) NOT TESTED: %s%s (%ld of 4)", kSideName[side],
                    haveHand ? "" : "*** no game-world hand (RigGripWorldRead) *** ",
                    haveSnap ? "" : "*** no published gather snapshot ***", s_q);
            }
        }
        // (a caught weapon is taken without a gather snapshot - plan 2026-12-11 Task 7; s reads empty then)
        // step 2 W7 (trace 20261211_1530): the hand holding the left-wielded weapon grabs nothing new (a lid, an item, a catch)
        const bool wieldBusy = side == 1 && WeaponHandLeft();
        if (!passed && !wieldBusy && H.lid < 0 && !H.item && haveHand && (haveSnap || g_catchTake[side] || g_gloveTake[side])) {
            // THE ARMORY'S TAKE (test vest-17): a real item the armory just spawned at this hand for a grip on its display model - taken
            // here like a grabbed world item. One shot, and only while fresh (a pending take never fires late).
            void* forced = static_cast<void*>(InterlockedExchangePointer(&g_forceTake[side], nullptr));
            if (forced && GetTickCount64() - g_forceTakeMs[side] > kForceTakeMaxMs) {
                LOG("lidhand: [ARMORY-TAKE] %s hand: item %p was pending %llu ms - stale, not taken", kSideName[side], forced,
                    GetTickCount64() - g_forceTakeMs[side]);
                forced = nullptr;
            }
            if (forced && !body) {
                LOG("lidhand: [ARMORY-TAKE] %s hand: item %p - *** no player body model - not taken ***", kSideName[side], forced);
                forced = nullptr;
            }
            if (forced) {
                LOG("lidhand: [ARMORY-TAKE] %s hand: taking the armory's item %p (%s)", kSideName[side], forced,
                    IsVt(forced, g_vtDropped) ? "DroppedItem" : "*** not a DroppedItem - taken as one ***");
            }
            float dl[kMaxPub], di[kMaxPub];
            for (int i = 0; i < s.ni; ++i) {
                di[i] = -1.0f;
                // NOT the item either hand carries (trace 20261124_1950, Jay: "Block it"): a carried chest item stays its container's
                // item and in reach, so the free hand took it again with its home read off the other hand's holder (RUN LA2's machete)
                if (s.item[i] == g_carried[0] || s.item[i] == g_carried[1]) { continue; }
                // a world item (trace 20261120_2210): in reach is enough; a DroppedItem flying to a target (an arrow / a thrown item in
                // flight - its own CanExecute +6E2430 refuses it then) is not grabbed
                if (s.ikind[i] != static_cast<int>(lh::ItemKind::Chest)) {
                    unsigned char flying = 0;
                    if (s.ikind[i] == static_cast<int>(lh::ItemKind::Dropped) &&
                        (!SafeReadByte(reinterpret_cast<uintptr_t>(s.item[i]) + kDropFlyingOff, &flying) || flying)) {
                        continue;
                    }
                    di[i] = looting::BoxDist(s.ibox[i], hw);
                    continue;
                }
                uintptr_t owner = 0;
                if (!ReadPtr(reinterpret_cast<uintptr_t>(s.item[i]) + kItemOwnerOff, &owner) ||
                    !IsVt(reinterpret_cast<void*>(owner), g_vtContainer) || State(reinterpret_cast<void*>(owner)) != kStateOpened) {
                    continue;
                }
                // reachable only while its container's lid is open past the open point (a closed lid hides them, spec §4.5) - for a
                // 2-door object, ANY of its doors (trace 20261121_1549); an owner not published at all stays reachable, as before
                bool published = false, anyOpen = false;
                for (int k = 0; k < s.nl && !anyOpen; ++k) {
                    if (reinterpret_cast<uintptr_t>(s.lid[k]) != owner) { continue; }
                    published = true;
                    LidState tmp{}; tmp.obj = s.lid[k]; tmp.row = s.row[k]; tmp.bone = s.bone[k];
                    float now = 0.0f;
                    anyOpen = LidNowDeg(tmp, &now) && now >= LidOpenFrac * RowOpenBase(tmp.row);
                }
                if (published && !anyOpen) { continue; }
                di[i] = looting::BoxDist(s.ibox[i], hw);
            }
            for (int i = 0; i < s.nl; ++i) {
                dl[i] = -1.0f;
                const int st = State(s.lid[i]);
                if (st == kStateLocked) {
                    // the grab stays refused on a locked lid - and now says so (trace 20261119_1135; it was silent in RUN LH3)
                    static LONG s_lockedGrab = 0;
                    if (edge && haveEdge[i] && zoneDist(i, hw) <= kLidEdgeReachM &&
                        InterlockedIncrement(&s_lockedGrab) <= 8) {
                        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("lidhand: [LIDHAND] GRAB REFUSED - LOCKED: %s hand on %s %p (state 10) - pick the lock first (the game's "
                            "prompt) (%ld of 8 logged)", kSideName[side], RowObject(s.row[i]), s.lid[i], s_lockedGrab);
                    }
                    continue;
                }
                if (st != kStateClosed && st != kStateOpened) { continue; }
                // THE LID ZONE (trace 20261118_2010): within kLidEdgeReachM of the lid's far edge, wherever the lid is now
                if (!haveEdge[i]) { continue; }
                dl[i] = zoneDist(i, hw);   // a free row: the rim ring (trace 20261122_1830)
            }
            const int bi = lh::NearestWithin(di, s.ni, LootReachM);
            int bl = bi < 0 ? lh::NearestWithin(dl, s.nl, kLidEdgeReachM) : -1;
            // THE DOOR TIE-BREAK (trace 20261121_1549): another door of the SAME object in reach -> the one whose leaf the hand is over
            // (the two edges meet at the seam, so the nearest edge alone cannot tell them apart). Never runs for a 1-door object.
            for (int k = 0; bl >= 0 && k < s.nl; ++k) {
                if (k == bl || s.lid[k] != s.lid[bl] || dl[k] < 0.0f || dl[k] > kLidEdgeReachM || !haveEdge[k]) { continue; }
                float over[2] = { -1.0f, -1.0f };
                const int cand[2] = { bl, k };
                for (int c = 0; c < 2; ++c) {
                    LidState tmp{}; tmp.obj = s.lid[cand[c]]; tmp.row = s.row[cand[c]]; tmp.bone = s.bone[cand[c]];
                    float pw[3], aw[3];
                    if (!HingeWorld(tmp, pw, aw)) { continue; }
                    const int e = cand[c];
                    const float em[3] = { (edgeA[e][0] + edgeB[e][0]) / 2, (edgeA[e][1] + edgeB[e][1]) / 2, (edgeA[e][2] + edgeB[e][2]) / 2 };
                    over[c] = lh::LeafOvershoot(pw, aw, em, hw);
                }
                if (over[0] >= 0.0f && over[1] >= 0.0f && over[1] < over[0]) { bl = k; }
            }
            // A GRIP-LOOT container (a purse, trace 20261121_2145): nearest in reach, after items and lids; any state is a zone (the
            // press on an opened one says so), the press only calls the game's open on a closed one
            int bo = -1;
            if (bi < 0 && bl < 0) {
                float dlo[kMaxPub];
                for (int i = 0; i < s.nloot; ++i) {
                    const int st = State(s.loot[i]);
                    dlo[i] = (st == kStateClosed || st == kStateOpened) ? looting::BoxDist(s.lootBox[i], hw) : -1.0f;
                }
                bo = lh::NearestWithin(dlo, s.nloot, LootReachM);
            }
            // RUN CO1 diagnostic: a grip press that takes nothing - the first 8 say what was published and how near the nearest
            // carriable was (any distance), or what blocked a press that HAD one in reach. COST: on a grip edge only.
            if (edge && (bi < 0 || g_padOwned[side] || !body) && bl < 0 && bo < 0) {
                static LONG s_p = 0;
                const LONG pn = InterlockedIncrement(&s_p);
                if (pn <= 8) {
                    int nc = 0;
                    float best = -1.0f;
                    for (int i = 0; i < s.ni; ++i) {
                        if (s.ikind[i] != static_cast<int>(lh::ItemKind::Carriable)) { continue; }
                        ++nc;
                        const float d = looting::BoxDist(s.ibox[i], hw);
                        if (best < 0.0f || d < best) { best = d; }
                    }
                    // [PROBE: CARRYHAND] gate=lid_by_hand  site=HEADSET  log-only=yes
                    LOG("lidhand: [CARRYHAND] PRESS %ld of 8 (%s hand) took nothing: %s | published %d item(s), %d carriable(s), nearest "
                        "carriable box %.3f m (reach %.2f) | hand (%.2f %.2f %.2f)", pn, kSideName[side],
                        bi >= 0 ? (g_padOwned[side] ? "*** an earlier poller owns this press (holster / two-hand / reload) ***"
                                                    : "*** no player body model ***")
                                : "nothing in reach", s.ni, nc, best, LootReachM, hw[0], hw[1], hw[2]);
                }
            }
            isNear = isNear || bi >= 0 || bl >= 0 || bo >= 0;
            // THE ENTRY BUZZ (Jay: "Buzz is fine"): a light pulse when this hand comes into a lid's / an item's zone
            const bool zone = bi >= 0 || bl >= 0 || bo >= 0;
            if (zone && !H.prevZone && RigTwoHandHaptic > 0.0f) {
                PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic * 0.35f, 15);
            }
            H.prevZone = zone;
            inZone = inZone || zone;
            // THE GRIP THROW's CATCH (plan 2026-12-11 Task 7): CatchTick named this hand's caught weapon this tick - it is THE item taken
            // (not the snapshot's nearest; its flying skip and the carried-items block above are not reached for it).
            // PICKUP EQUIP (Jay 2026-12-11: "physically grab it, and immediately use it as an equipped weapon. However, if I already
            // have a weapon in my hand, I MUST empty the hand"): a weapon grabbed by a busy hand is refused - not even carried.
            // THE ARMORY'S TAKE (test vest-17): `forced` - the armory's spawned item, taken like a world item.
            void* const caught = g_catchTake[side];
            // THE GRAVITY GLOVES' LOOT PULL (Jay 2026-12-23; upstream 1.2.5's path): gravglove.cpp named this hand's pulled item - taken
            // here like the catch (no grip edge: the grip is held), with the flight from where it lay (gloveW0). The catch keeps priority.
            void* const gloved = (forced || caught) ? nullptr : g_gloveTake[side];
            const bool wantTake = forced || caught || gloved || (edge && !g_padOwned[side] && bi >= 0);
            int wType = -1;
            bool weapon = false, grabRefused = false;
            if (wantTake && body && !caught) {
                const lh::ItemKind k0 = forced ? lh::ItemKind::Dropped : gloved ? static_cast<lh::ItemKind>(g_gloveKind[side]) : static_cast<lh::ItemKind>(s.ikind[bi]);
                void* const it0 = forced ? forced : gloved ? gloved : s.item[bi];
                weapon = PickupEquip && k0 != lh::ItemKind::Carriable && IsWieldable(it0, k0, &wType);
                if (weapon && !FistSwapHandEmpty(reinterpret_cast<uintptr_t>(g_player), side)) {
                    grabRefused = true;
                    PulseController(side == 0 ? kRightHand : kLeftHand, 0.9f, 25);
                    static LONG s_busy = 0;
                    if (InterlockedIncrement(&s_busy) <= 40) {
                        LOG("lidhand: [PICKUP-EQUIP] GRAB REFUSED %s hand: weapon %p (type %d) - the hand already holds a weapon; "
                            "holster it, put it in the satchel or drop it first", kSideName[side], it0, wType);
                    }
                }
            }
            if (wantTake && body && !grabRefused) {
                if (caught) { g_catchTake[side] = nullptr; }
                if (gloved) { g_gloveTake[side] = nullptr; }
                void* item = forced ? forced : caught ? caught : gloved ? gloved : s.item[bi];
                const lh::ItemKind kind = (forced || caught) ? lh::ItemKind::Dropped
                                        : gloved ? static_cast<lh::ItemKind>(g_gloveKind[side]) : static_cast<lh::ItemKind>(s.ikind[bi]);
                // the glove flight's start: each ROOT element's world BEFORE the attach, in element order (upstream 1.2.5)
                H.gloveN = 0;
                if (gloved) {
                    int nE = 0;
                    if (g_elemNum && SafeElemNum(item, &nE)) {
                        for (int e = 0; e < nE && H.gloveN < kMaxPlaced; ++e) {
                            int par = -2;
                            if (SafeElemParent(item, e, &par) && par < 0 && SafeElemWorld(item, e, H.gloveW0[H.gloveN])) {
                                H.gloveElem[H.gloveN++] = e;
                            }
                        }
                    }
                }
                // A PILE (HeavyObjectsSpawner, trace 20261126_1500): its own spawn once, then the object it handed out is the one taken
                if (kind == lh::ItemKind::Carriable && IsVt(item, g_vtHeavySpawner)) {
                    // only when the take can follow (review minor 4, trace 20261126_1800): a spawn whose take is refused leaves its
                    // object at the pile with the pile "one out" (SafeSpawnFrom then refuses every later grip)
                    int holderElem = -1;
                    const bool worldOk = HandCarryWorldTakeReady();
                    if (body) { SafeElemId(body, side == 0 ? "R_HandHolder" : "L_HandHolder", &holderElem); }
                    void* spawned = nullptr;
                    if (!lh::PileSpawnReady(worldOk, body != nullptr, holderElem)) {
                        // [PROBE: CARRYHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("lidhand: [CARRYHAND] SPAWN NOT ASKED %s hand: pile %p - the take could not follow (%s) - nothing spawned",
                            kSideName[side], item, !worldOk ? "the world take's exports are not ready" : !body ? "no player body"
                                                                                               : "the hand's holder element not found");
                    } else {
                        spawned = SafeSpawnFrom(item);
                        // [PROBE: CARRYHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("lidhand: [CARRYHAND] SPAWN %s hand: pile %p -> %s %p", kSideName[side], item,
                            spawned ? (IsVt(spawned, g_vtHeavy) ? "HeavyObject" : "*** an object of another class ***") : "*** REFUSED "
                            "(one already out, nothing handed out, or a fault) - not taken ***", spawned);
                    }
                    item = spawned;
                }
                const bool world = kind != lh::ItemKind::Chest;
                uintptr_t owner = 0;
                int home = -1, onElem = -1;
                if (!world) { ReadPtr(reinterpret_cast<uintptr_t>(item) + kItemOwnerOff, &owner); }
                const float ident[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
                // The hand's GRIP SOCKET, where the game hangs every held item (INV-493: a holder-less item sits at identity on it) -
                // in the palm; r_hand / l_hand put the item at the wrist (trace 20261120_1900, Jay: "it doesn't sit in the palm").
                const char* const holderName = side == 0 ? "R_HandHolder" : "L_HandHolder";
                // THE GRIP THROW's CATCH: the game's own plain-drop bookkeeping first (+6E2730 - +1376 / +1412 cleared, +1304 stamped,
                // the thrower = the player; R13) - only then is it taken. No stop call -> not taken (it flies on, named below).
                const int stopRc = caught ? SafeStopFlight(item, g_player) : 1;
                // Fix list F3a (trace 20261211_1420): the stop's take stamp +1304 written back by 0.6 s, so the game's own take accepts
                // the caught weapon as soon as the thrown one has been removed (CanExecute :41-42's 0.5 s). Said on the CAUGHT line.
                float stampWas = -1.0f;
                if (!caught && weapon && kind == lh::ItemKind::Dropped) {   // M3: taken by the hand within 0.5 s of its drop - the same
                    float was = 0.0f;
                    SafeBackdateTake(item, kTakeBackdateSec, &was);
                }
                const int backRc = (caught && stopRc == 1) ? (SafeBackdateTake(item, kTakeBackdateSec, &stampWas) ? 1 : -1) : 0;
                // a chest item hangs off its container's hook element; a world item off none (HandCarryTakeWorld refuses one that does)
                const bool taken = stopRc == 1 && item && SafeElemId(body, holderName, &onElem) && onElem >= 0 &&
                    (world ? HandCarryTakeWorld(H.carry, item, body, onElem, ident)
                           : (SafeParentMeshElem(item, &home) && home >= 0 &&
                              HandCarryTakeAs(H.carry, item, reinterpret_cast<void*>(owner), home, body, onElem, ident)));
                if (taken) {
                    H.item = item;
                    H.itemOwner = reinterpret_cast<void*>(owner);
                    H.kind = kind;
                    g_carried[side] = item;
                    H.caught = caught != nullptr;   // the grip throw's catch (plan 2026-12-11 Task 7)
                    H.promoteSaid = false;
                    H.waitSaid = false;
                    H.backdated = backRc == 1 ? stampWas : -1.0f;
                    // a glove pull (trace 20261221_1420): fly from W0 when every start pose was read, else the snap (today's take)
                    H.gloveFly = gloved != nullptr && H.gloveN > 0;
                    if (gloved) {
                        LARGE_INTEGER gq;
                        QueryPerformanceCounter(&gq);
                        H.gloveQpc0 = gq.QuadPart;
                        H.gloveMs = g_gloveFlightMs[side];
                        g_gloveResult[side] = 1;
                        g_gloveWhy[side] = H.gloveFly ? "taken - it flies to the hand" : "taken - SNAP (no start pose read: no flight)";
                    }
                    if (caught) {
                        LARGE_INTEGER cq;
                        QueryPerformanceCounter(&cq);
                        H.caughtQpc = cq.QuadPart;
                    }
                    InterlockedIncrement(&g_nTake);
                    if (RigTwoHandHaptic > 0.0f) { PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic, 40); }
                    // A held DroppedItem stops simulating: physics OFF right after the attach, the same tick (the game's +ECF2E0 does it
                    // just before its attach; no physics step runs between the two on this thread). Its OnDetached restarts it.
                    // A carriable (trace 20261126_1500): the same physics OFF; ITS detach restarts nothing - ReleaseItem turns it back on.
                    const bool physKind = kind == lh::ItemKind::Dropped || kind == lh::ItemKind::Carriable;
                    H.physOff = physKind && SafePhysicsOff(item);
                    if (kind == lh::ItemKind::Carriable) { H.hist.Clear(); }   // the let-go velocity is the motion AFTER the take
                    char physText[96] = "";
                    if (physKind) {
                        strcpy_s(physText, H.physOff ? " | physics OFF while held (the game's slot +256 type 0)"
                                                     : " | *** physics NOT switched off (no bind / faulted) - it may fight the hand ***");
                    }
                    // The game's loose-item category while carried: the player's headroom check stops seeing it at the shoulder
                    // (trace 20261120_1634). Restored at the give-back (ReleaseItem). An event - never per frame. Set only when it
                    // differs (DroppedItem / spawners already carry 2048 - INV-758), so only a change is ever restored.
                    char catText[224] = " | collision category not changed (PhysicsBind export missing)";   // 112 + physText (<= 96)
                    H.catSet = false;
                    if (g_physBind) {
                        int cat = 0;
                        if (!SafeGetCategory(item, &cat)) {
                            strcpy_s(catText, " | *** collision category NOT changed: the bind read faulted ***");
                        } else if (cat == kLooseItemCategory) {
                            sprintf_s(catText, " | collision category already %d (the game's loose-item value)", cat);
                        } else if (SafeSetCategory(item, kLooseItemCategory)) {
                            H.savedCat = cat;
                            H.catSet = true;
                            sprintf_s(catText, " | collision category %d -> %d (the game's loose-item value)", cat, kLooseItemCategory);
                        } else {
                            strcpy_s(catText, " | *** collision category NOT changed: the bind write faulted ***");
                        }
                    }
                    strcat_s(catText, physText);
                    // The drawn-hand placement (trace 20261120_2000): latch each ROOT-LEVEL element's local now (the item sits at
                    // identity on the holder, so its object frame IS the holder frame); every tick writes them from the drawn hand.
                    H.placeN = 0;
                    H.placeSaidFail = false;
                    int nEl = 0;
                    char placeText[96] = " | drawn-hand placement OFF (exports missing)";
                    if (g_setWorld && g_elemNum && SafeElemNum(item, &nEl)) {
                        for (int e = 0; e < nEl && H.placeN < kMaxPlaced; ++e) {
                            int par = -2;
                            if (SafeElemParent(item, e, &par) && par < 0 && SafeLocal(item, e, H.placeLocal[H.placeN])) {
                                H.placeElem[H.placeN++] = e;
                            }
                        }
                        sprintf_s(placeText, " | placed from the drawn hand: %d root element(s) of %d", H.placeN, nEl);
                    }
                    // a glove flight starts where the item lay THIS tick too (the placement above ran before the take; without this
                    // write the item would sit on the holder for one frame)
                    for (int k = 0; H.gloveFly && k < H.gloveN; ++k) { SafeSetWorld(item, H.gloveElem[k], H.gloveW0[k]); }
                    // The item's mesh, once per take (trace 20261120_1905): the base name every per-item pose row is keyed by.
                    char itemMesh[96] = "(name not read)";
                    {
                        char full[96] = {};
                        if (g_getMeshName && SafeMeshName(item, full, sizeof(full))) {
                            const char* s = full;
                            for (const char* q = full; *q; ++q) { if (*q == '/' || *q == '\\') { s = q + 1; } }
                            strncpy_s(itemMesh, sizeof(itemMesh), s, _TRUNCATE);
                            char* dot = strrchr(itemMesh, '.');
                            if (dot) { *dot = 0; }
                        }
                    }
                    // Jay's approved grip for this mesh (trace 20261120_2057): the row, this side's item frame in the drawn socket frame;
                    // published to the finger pass AFTER g_carried. An event - never per frame.
                    const int prow = lh::PoseFind(kLidPoseNames.n, kLidPoseCount, itemMesh);
                    H.poseRow = prow;
                    const float ident12[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
                    for (int k = 0; k < 12; ++k) { H.rel[k] = ident12[k]; }
                    if (prow >= 0) {
                        const LidPoseRow& PR = kLidPoses[prow];
                        for (int r = 0; r < 3; ++r) {
                            for (int c = 0; c < 3; ++c) { H.rel[4 * r + c] = PR.relR[side][3 * r + c]; }
                            H.rel[4 * r + 3] = PR.relT[side][r];
                        }
                    }
                    // Test vest-9 (Jay: "when equipping the molotov in the left hand, it showed an inverse model, the molotov was
                    // upside down"): with no pose row the item sits at identity on the holder, and L_HandHolder is the mirror of the
                    // right one - the same turn a left akimbo weapon takes (left_weapon_rot, default roll 180), about the holder.
                    if (prow < 0 && side == 1) {
                        const float kD = 0.01745329f;
                        const float px = LeftWeaponRot[0] * kD, yy = LeftWeaponRot[1] * kD, rz = LeftWeaponRot[2] * kD;
                        const float cp = cosf(px), sp = sinf(px), cy = cosf(yy), sy = sinf(yy), cr = cosf(rz), sr = sinf(rz);
                        const float Rx[9] = { 1, 0, 0, 0, cp, -sp, 0, sp, cp };
                        const float Ry[9] = { cy, 0, sy, 0, 1, 0, -sy, 0, cy };
                        const float Rz[9] = { cr, -sr, 0, sr, cr, 0, 0, 0, 1 };
                        float t1[9], C[9];
                        for (int r = 0; r < 3; ++r) {
                            for (int c = 0; c < 3; ++c) {
                                t1[3 * r + c] = Rx[3 * r] * Ry[c] + Rx[3 * r + 1] * Ry[3 + c] + Rx[3 * r + 2] * Ry[6 + c];
                            }
                        }
                        for (int r = 0; r < 3; ++r) {
                            for (int c = 0; c < 3; ++c) {
                                C[3 * r + c] = t1[3 * r] * Rz[c] + t1[3 * r + 1] * Rz[3 + c] + t1[3 * r + 2] * Rz[6 + c];
                            }
                        }
                        for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { H.rel[4 * r + c] = C[3 * r + c]; } }
                    }
                    InterlockedExchange(&g_poseRow[side], prow);
                    char poseText[96];
                    if (prow >= 0) {
                        sprintf_s(poseText, " | pose row %d (Jay's grip, %s hand)", prow, kSideName[side]);
                    } else {
                        strcpy_s(poseText, " | NO POSE ROW (today's placement, the game's fingers)");
                    }
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] TAKE %s hand: %s item %p mesh '%s' from %s %p (its hook element %d) - drawn on %s "
                        "(element %d) until let go%s%s%s", kSideName[side], KindName(kind), item, itemMesh,
                        world ? "the world (home = its world matrix)" : "container", reinterpret_cast<void*>(owner), home,
                        holderName, onElem, catText, placeText, poseText);
                    if (kind == lh::ItemKind::Carriable) {
                        // [PROBE: CARRYHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("lidhand: [CARRYHAND] TAKE %s hand: %s %p mesh '%s' - the game's take NOT called (no game carry, "
                            "no RT throw); physics %s; let go = thrown with the hand's velocity", kSideName[side],
                            IsVt(item, g_vtExploding) ? "ExplodingObject" : IsVt(item, g_vtHeavy) ? "HeavyObject" : "*** other class ***",
                            item, itemMesh, H.physOff ? "OFF while held" : "*** NOT switched off ***");
                    }
                    if (caught && (backRc != 1 || !H.physOff)) {   // 1.2 (trace 20261213_2130): only a failed catch take - CAUGHT cut
                        char stampText[128];
                        if (backRc == 1) {
                            sprintf_s(stampText, "take stamp +1304 %.3f -> %.3f (back-dated %.1f s)", stampWas, stampWas - kTakeBackdateSec,
                                      kTakeBackdateSec);
                        } else {
                            strcpy_s(stampText, "*** take stamp NOT back-dated (faulted) - the game's take waits its 0.5 s ***");
                        }
                        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
                        LOG("lidhand: [GRIPTHROW] CAUGHT %s hand: weapon %p '%s' - its flight stopped by the game's +6E2730, carried on %s "
                            "(physics %s) | %s%s", kSideName[side], item, itemMesh, holderName, H.physOff ? "OFF" : "*** NOT OFF ***",
                            stampText,
                            side == 0 ? " | drawn once the game has removed the thrown weapon and its take accepts it"
                                      : " | CARRIED in the left hand (step 1); the right hand's press on it draws it");
                    }
                    if (weapon && !caught) {
                        LOG("lidhand: [PICKUP-EQUIP] %s hand grabbed weapon %p (type %d) - taking it into the inventory and the hand",
                            kSideName[side], item, wType);
                        ReleaseItem(side, false, false, false, false, true);
                    }
                } else {
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] REFUSED take of %s item %p (%s hand): home element %d, hand element %d - not carried%s",
                        KindName(kind), item, kSideName[side], home, onElem,
                        world ? " (a world item: see WORLD TAKE REFUSED / WORLD CARRY for the reason)" : "");
                    if (gloved) {
                        g_gloveResult[side] = -1;
                        g_gloveWhy[side] = "lidhand's take refused (see the REFUSED take line above)";
                    }
                    if (caught) {
                        // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
                        LOG("lidhand: [GRIPTHROW] CATCH TAKE REFUSED %s hand: weapon %p | stop call %s | %s", kSideName[side], item,
                            stopRc == 1 ? "made" : stopRc == 0 ? "*** NOT MADE - its vfunc +1568 is not +6E2730 (or not resolved) ***"
                                                               : "*** FAULTED ***",
                            stopRc == 1 ? "the take refused (see REFUSED above) - it falls as a plain drop (WH1's pickup)"
                                        : "it flies on (the game's own flight)");
                    }
                }
            } else if (edge && !g_padOwned[side] && bl >= 0) {
                const int k = NewLidSlot(s.lid[bl], s.row[bl], s.bone[bl]);
                float pivotW[3], axisW[3], now = 0.0f;
                float pwg[12];
                const bool freeRow = k >= 0 && FreeRim(g_lids[k].row) >= 0;
                if (k >= 0 && HingeWorld(g_lids[k], pivotW, axisW) && LidNowDeg(g_lids[k], &now) &&
                    (!IsClipRow(g_lids[k].row) || SafeParentWorld(g_lids[k].obj, g_lids[k].bone, pwg)) &&
                    (!freeRow || FreeGrab(side, g_lids[k], pwg))) {   // a FREE LIFT row (trace 20261122_1830): rides the drawn holder
                    LidState& L = g_lids[k];
                    H.lid = k;
                    H.lidAtGrab = lh::ClampLid(now, RowEnd(L.row));
                    memcpy(H.grabW, hw, sizeof(H.grabW));
                    if (IsClipRow(L.row)) {
                        // the hand's point in the bone's OWN frame at the grab (trace 20261121_2145): g = inv(parentW . L(t)) . hand
                        float Lt[12], Wb[12];
                        RowLocal(L.row, H.lidAtGrab, Lt);
                        Mul34(pwg, Lt, Wb);
                        const float d[3] = { hw[0] - Wb[3], hw[1] - Wb[7], hw[2] - Wb[11] };
                        for (int c = 0; c < 3; ++c) { H.clipG[c] = Wb[0 * 4 + c] * d[0] + Wb[1 * 4 + c] * d[1] + Wb[2 * 4 + c] * d[2]; }
                        if (ClipSmoothed(L.row)) {
                            // the BASKET cover (trace 20261121_2225): the grab point ON the rim under the hand (the grab edge, bone frame),
                            // not the hand's own point (0.19 m off the rim in RUN CF2) - its path no longer loops round the hand
                            const float* e = RowEdge(L.row);
                            float rim[3];
                            lh::SegClosest(e, e + 3, H.clipG, rim);
                            for (int c = 0; c < 3; ++c) { H.clipG[c] = rim[c]; }
                        }
                        H.clipT = H.lidAtGrab;
                        H.clipQpc = 0;
                    }
                    L.deg = H.lidAtGrab;
                    L.gameClip = false;
                    L.writing = true;
                    L.easing = false;      // a grab mid-ease takes the lid from our eased angle (trace 20261119_1310)
                    L.checkHold = false;
                    // L1 (test 5, Jay: "parts/weapons spawns inside loot containers should spawn when we grab the door to that container,
                    // not after we get it half way open"): a CLOSED hinge / clip lid is opened for the game HERE - its execute makes the
                    // loot now - and the hand keeps it: the lid gets `hold` (written every tick, even shut, so the game's open pose never
                    // shows; an opened object leaves the gathered triggers, `hold` puts it back on the grab list), its other doors are
                    // held as at the open point, and the stage jumps to its end so no clip plays under our writes. The items stay out of
                    // reach until a door is past the open point (the item gate). A FREE LIFT cover keeps its lift rule.
                    if (LidOpenAtGrab && !H.free && State(L.obj) == kStateClosed) {
                        int others = 0, held = 0;
                        HoldOtherDoors(side, L, s, haveSnap, &others, &held);
                        L.hold = true;
                        const bool ok = SafeExecute(g_player, L.obj);
                        const int st = State(L.obj);
                        InterlockedIncrement(&g_nOpen);
                        int key = -1;
                        const bool jumped = ok && st == kStateOpened && SafeOpenJump(L.obj, &key);
                        WriteLid(L, H.lidAtGrab);   // our angle again at once, over whatever the execute's pose wrote
                        L.grabOpened = ok && st == kStateOpened;
                        L.grabMaxDeg = H.lidAtGrab;
                        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("lidhand: [LIDHAND] OPEN AT GRAB %s %p at %.1f %s: the game's own execute (+B9B930) %s -> state %d (want 1) "
                            "| open jump (stage key %d): %s | the hand keeps the lid (held), items reachable past %.1f | other doors %d, "
                            "held shut %d%s", RowObject(L.row), L.obj, H.lidAtGrab, RowUnit(L.row), ok ? "called" : "*** FAULTED ***",
                            st, key, jumped ? "jumped to its end" : !g_playStage ? "OFF (see READY)" : st != kStateOpened ? "not tried"
                            : "*** REFUSED / FAULTED ***", LidOpenFrac * RowOpenBase(L.row), others, held,
                            others > held ? " *** NOT ALL HELD ***" : !haveSnap ? " (no snapshot this tick)" : "");
                    }
                    InterlockedIncrement(&g_nGrab);
                    if (RigTwoHandHaptic > 0.0f) { PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic, 40); }
                    const float em[3] = { (edgeA[bl][0] + edgeB[bl][0]) / 2, (edgeA[bl][1] + edgeB[bl][1]) / 2,
                                          (edgeA[bl][2] + edgeB[bl][2]) / 2 };
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] GRAB %s hand: %s %p (state %d) at %.1f %s, hand %.3f m from the lid's edge (zone %.2f) | "
                        "hand %.3f m from the hinge line, the edge %.3f m (equal = on the edge; larger = more hand travel per degree)%s",
                        kSideName[side], RowObject(L.row), L.obj, State(L.obj), H.lidAtGrab, RowUnit(L.row), dl[bl], kLidEdgeReachM,
                        lh::LineDist(pivotW, axisW, hw), lh::LineDist(pivotW, axisW, em),
                        H.free ? " | FREE LIFT - the hand's distance is to the RIM RING; the cover rides the hand, let go lifted > 0.20 m = "
                                 "the game's open" : "");
                } else {
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] REFUSED grab of %p (%s hand): %s", s.lid[bl], kSideName[side],
                        k < 0 ? "no free lid slot" : freeRow ? "a FREE LIFT cover, but no drawn hand pose / the lid's local or parent "
                        "world did not read" : "the hinge / lid local did not read");
                }
            } else if (edge && !g_padOwned[side] && bo >= 0) {
                // GRIP LOOT (trace 20261121_2145, Jay: "just holding grip on the item to loot it should be enough"): the game's own
                // execute on a CLOSED purse - its open is the money pickup ("pick_up_money", Trigger_Open). An opened one: no call.
                void* obj = s.loot[bo];
                const int st0 = State(obj);
                if (st0 == kStateClosed) {
                    const bool ok = SafeExecute(g_player, obj);
                    const int st = State(obj);
                    InterlockedIncrement(&g_nOpen);
                    if (RigTwoHandHaptic > 0.0f) { PulseController(side == 0 ? kRightHand : kLeftHand, RigTwoHandHaptic, 40); }
                    char mesh[96] = "(name not read)";
                    SafeMeshName(obj, mesh, sizeof(mesh));
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] GRIP LOOT %s hand: %s %p - the game's own execute (+B9B930) %s -> state %d (want 1 = opened, "
                        "the loot taken)", kSideName[side], mesh, obj, ok ? "called" : "*** FAULTED ***", st);
                } else {
                    static void* s_lootRefSaid[8] = {};
                    static LONG  s_lootRefN = 0;
                    bool said = false;
                    for (void* p : s_lootRefSaid) { said = said || p == obj; }
                    if (!said && s_lootRefN < 8) {
                        s_lootRefSaid[s_lootRefN++] = obj;
                        // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                        LOG("lidhand: [LIDHAND] GRIP LOOT REFUSED %s hand: %p is in state %d (not closed - already looted); no call "
                            "(%ld of 8 objects logged)", kSideName[side], obj, st0, s_lootRefN);
                    }
                }
            }
            // A MISS names itself (trace 20261119_1215; RUN LH5's 13 unowned presses logged nothing): a grip edge that started no
            // grab / take with a lid edge or an item within 1.5 m. Raw distances (every published lid / item, whatever its state).
            if (edge && H.lid < 0 && !H.item && bo < 0) {
                float ml = -1.0f, mi = -1.0f;
                int li = -1;
                for (int i = 0; i < s.nl; ++i) {
                    if (!haveEdge[i]) { continue; }
                    const float d = zoneDist(i, hw);
                    if (ml < 0.0f || d < ml) { ml = d; li = i; }
                }
                for (int i = 0; i < s.ni; ++i) {
                    const float d = looting::BoxDist(s.ibox[i], hw);
                    if (mi < 0.0f || d < mi) { mi = d; }
                }
                static LONG s_miss = 0;
                if (((ml >= 0.0f && ml < 1.5f) || (mi >= 0.0f && mi < 1.5f)) && InterlockedIncrement(&s_miss) <= 40) {
                    // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                    LOG("lidhand: [LIDHAND] MISS %s hand press: nearest lid edge %.3f m (%s, state %d; zone %.2f), nearest item %.3f m "
                        "(reach %.2f; item %s) | press owned elsewhere %ld (a holster / two-hand / reload / loot took it) | in a zone %d "
                        "(%ld of 40 logged)", kSideName[side], ml, li >= 0 ? RowObject(s.row[li]) : "none",
                        li >= 0 ? State(s.lid[li]) : -1, kLidEdgeReachM, mi, LootReachM,
                        bi >= 0 ? "in reach" : "none in reach (closed / below the open point / not open)", g_padOwned[side],
                        zone ? 1 : 0, s_miss);
                }
            }
        }
        if (g_catchTake[side]) {
            // THE GRIP THROW's CATCH: CatchTick named a catch for this hand but its take block did not run this tick - said, not kept
            // [PROBE: GRIPTHROW] gate=weapon_throw_grip  site=HEADSET  log-only=no
            LOG("lidhand: [GRIPTHROW] CATCH NOT TAKEN %s hand: weapon %p - %s; it flies on (no longer offered)", kSideName[side],
                g_catchTake[side],
                !body ? "no player body model" : !haveHand ? "no game-world hand this tick" : passed ? "this press passed a weapon"
                                                         : "the hand already holds a lid / an item");
            g_catchTake[side] = nullptr;
        }
        if (g_gloveTake[side]) {
            // THE GRAVITY GLOVES (trace 20261221_1420): a pull named for this hand that its take block did not take this tick - refused
            // with the reason, never kept for a later tick
            g_gloveResult[side] = -1;
            g_gloveWhy[side] = !body ? "no player body model" : !haveHand ? "no game-world hand this tick"
                             : passed ? "this press passed a weapon" : wieldBusy ? "the left hand wields a weapon"
                             : (H.lid >= 0 || H.item) ? "the hand already holds a lid / an item" : "the catch took this hand this tick";
            g_gloveTake[side] = nullptr;
        }
        InterlockedExchange(&g_busy[side], isNear ? 1 : 0);
        InterlockedExchange(&g_zone[side], inZone ? 1 : 0);
    }
    // ---- lids released off rest keep their angle (visual only), until the game's clip owns them or they are far ----
    float any[3];
    const bool haveAny = HandWorldPos(0, any) || HandWorldPos(1, any);
    for (int i = 0; i < kMaxLids; ++i) {
        LidState& L = g_lids[i];
        if (!L.obj || g_hand[0].lid == i || g_hand[1].lid == i) { continue; }
        if (!IsVt(L.obj, g_vtContainer)) { L = LidState{}; continue; }
        // the tick after the ease (nothing of ours written since): the game's own pose, once per object (trace 20261119_1310)
        if (L.checkHold) {
            L.checkHold = false;
            float gameDeg = -1.0f;
            const bool read = LidNowDeg(L, &gameDeg);
            static LONG s_hold = 0;
            if (InterlockedIncrement(&s_hold) <= 8) {
                // [PROBE: LIDHAND] gate=lid_by_hand  site=HEADSET  log-only=no
                LOG("lidhand: [LIDHAND] HOLD %s %p - after the ease the game's own pose reads %s%.1f %s (open end %.1f; ~open = the "
                    "jump held, ~0 = it fell back closed) | state %d (%ld of 8 logged)", RowObject(L.row), L.obj,
                    read ? "" : "*** UNREAD *** ", gameDeg, RowUnit(L.row), RowEnd(L.row), State(L.obj), s_hold);
            }
        }
        if (L.easing) {
            // from the hand's angle to the open angle over kOpenEaseS (smoothstep), then the game's jumped pose holds it
            static LONGLONG s_freq = 0;
            if (!s_freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); s_freq = f.QuadPart; }
            LARGE_INTEGER q;
            QueryPerformanceCounter(&q);
            const float t = static_cast<float>(static_cast<double>(q.QuadPart - L.easeT0) / static_cast<double>(s_freq)) / kOpenEaseS;
            if (t >= 1.0f) {
                L.easing = false;
                L.writing = false;
                L.gameClip = true;
                L.checkHold = true;
                continue;
            }
            const float u = t <= 0.0f ? 0.0f : t * t * (3.0f - 2.0f * t);
            L.deg = L.easeFrom + (RowEnd(L.row) - L.easeFrom) * u;
            WriteLid(L, L.deg);
            continue;
        }
        if (!L.writing || L.gameClip) { continue; }
        float box[6];
        if (haveAny && SafeBox(L.obj, box) && looting::BoxDist(box, any) > kDropDistM) { L.writing = false; continue; }
        WriteLid(L, L.deg);
    }
}

float LidHandDoorReach(int side)
{
    if (!DoorGripOpen || !LidByHand || side < 0 || side > 1) { return -1.0f; }
    const ULONGLONG age = GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_doorMs[side], 0, 0));
    const LONG mm = InterlockedCompareExchange(&g_doorMm[side], 0, 0);
    return age < 250 && mm >= 0 ? static_cast<float>(mm) / 1000.0f : -1.0f;
}

// WEAPONS DH1, pad thread: whose this press is (doorhand::Press). early = in LidHandPoll, before the loot query; late = after every other owner.
static void DoorPadStep(int side, bool down, bool owned, bool early, bool& withhold)
{
    const float m = LidHandDoorReach(side);
    static bool s_was[2] = {};
    bool cand = m >= 0.0f;
    if (early) {   // the weapon in the other hand may be nearer than the door (gripclaim_logic.h), decided at the press
        const bool edge = down && !s_was[side];
        s_was[side] = down;
        cand = !GripPlaceGivesWay(side, gripclaim::kDoor, "the door", owned ? -1.0f : m, edge, down) && cand;
    }
    if (g_doorPress[side].Step(down, owned, cand, early, GetTickCount64())) {
        InterlockedExchange(&g_doorOwns[side], 1);
        InterlockedExchange(&g_doorReq[side], 1);
    }
    if (!g_doorPress[side].claim) { InterlockedExchange(&g_doorOwns[side], 0); }
    if (g_doorPress[side].claim) { withhold = true; }
}

void LidHandPoll(bool vrGrip, bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1)
{
    withholdL1 = withholdR1 = false;
    if (!LidByHand || !vrGrip) { return; }
    float sqL = 0.0f, sqR = 0.0f;
    const bool downL = GetControllerSqueeze(kLeftHand, sqL) && sqL >= kGrip;
    const bool downR = GetControllerSqueeze(kRightHand, sqR) && sqR >= kGrip;
    InterlockedExchange(&g_padOwned[1], downL && leftOwned ? 1 : 0);
    InterlockedExchange(&g_padOwned[0], downR && rightOwned ? 1 : 0);
    // a fuse in / within reach of the hand withholds its bumper too (trace 20261204_1118 - the lids' rule)
    // ... and a switch handle in / within reach of the hand (trace 20261209_1435)
    // (upstream 1.2.5 also withholds for its own gravity glove here; ours withholds in GravGlovePoll)
    withholdL1 = downL && !leftOwned && (g_busy[1] != 0 || FuseHandBusy(1) || SwitchHandBusy(1));
    withholdR1 = downR && !rightOwned && (g_busy[0] != 0 || FuseHandBusy(0) || SwitchHandBusy(0));
    DoorPadStep(1, downL, leftOwned || withholdL1, true, withholdL1);
    DoorPadStep(0, downR, rightOwned || withholdR1, true, withholdR1);
}

void LidHandDoorPollLate(bool leftOwned, bool rightOwned, bool& withholdL1, bool& withholdR1)
{
    float sqL = 0.0f, sqR = 0.0f;
    DoorPadStep(1, GetControllerSqueeze(kLeftHand, sqL) && sqL >= kGrip, leftOwned, false, withholdL1);
    DoorPadStep(0, GetControllerSqueeze(kRightHand, sqR) && sqR >= kGrip, rightOwned, false, withholdR1);
}

bool LidHandDoorAtHandle(int side)
{
    return DoorGripOpen && (side == 0 || side == 1) && InterlockedCompareExchange(&g_doorAtHandle[side], 0, 0) && LidHandDoorReach(side) >= 0.0f;
}

bool LidHandDoorPin(int side, float pos[3])
{
    if (side < 0 || side > 1 || !g_doorSide[side].hold) { return false; }
    const DoorInfo* d = g_doorSide[side].hold;
    float W[12];
    if (!IsVt(d->obj, g_vtDoor) || !SafeElemWorld(d->obj, d->leafElem, W)) { return false; }
    doorhand::ToWorld(W, g_doorSide[side].holdAt, pos);
    return true;
}

bool LidHandHandInZone(int side)
{
    if (!LidByHand || side < 0 || side > 1) { return false; }
    // a fuse within reach / in the hand: the climb grab and the hip holster yield as at a lid (trace 20261204_1118)
    if (FuseHandBusy(side)) { return true; }
    if (SwitchHandBusy(side)) { return true; }   // a switch handle within reach / in the hand (trace 20261209_1435)
    if (g_ready != 1) { return false; }
    return g_zone[side] != 0;
}

int LidBackpackUsed()
{
    uintptr_t g = 0, inv = 0, cont = 0;
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd || !ReadPtr(reinterpret_cast<uintptr_t>(gd) + DLVR_LID_GD_RVA(kPlayerGlobalRva), &g) || !g || !ReadPtr(g + 1920, &inv) || !inv ||
        !ReadPtr(inv + 2360, &cont) || !cont) { return -1; }
    InvVec v = {};
    if (!InvEnumOne(reinterpret_cast<void*>(cont), 4, &v) || (v.n && !v.d)) { return -1; }
    int n = 0;
    for (uint32_t i = 0; i < v.n; ++i) {
        uintptr_t e = 0;
        if (ReadPtr(reinterpret_cast<uintptr_t>(v.d) + static_cast<uintptr_t>(i) * sizeof(void*), &e) && e) { PackCountOne(e, &n); }
    }
    free(v.d);
    return n;
}

// SD1: a grip took a story door - the game's use button for a moment, so the game does exactly what X does (its walk-up, its scene)
bool LidHandUseTap()
{
    const LONG64 until = InterlockedCompareExchange64(&g_useTapUntil, 0, 0);
    return until != 0 && GetTickCount64() < static_cast<ULONGLONG>(until);
}

// The vest (vest.cpp): the inventory as entries / ItemIDs / stack counts. -1 = the snapshot failed. Game thread.
int LidInvList(uintptr_t* entries, int* ids, int* counts, int max)
{
    static InvSnap s;
    if (!InvSnapshot(s)) { return -1; }
    const int n = s.n < max ? s.n : max;
    for (int i = 0; i < n; ++i) {
        entries[i] = reinterpret_cast<uintptr_t>(s.p[i]);
        ids[i] = s.id[i];
        counts[i] = s.count[i];
    }
    return n;
}

bool LidHandCarriedInfo(int side, int* id, int* type, char* mesh, size_t meshCap)
{
    if (mesh && meshCap) { mesh[0] = 0; }
    if (!LidByHand || side < 0 || side > 1) { return false; }
    const HandState& H = g_hand[side];
    if (!H.item || H.kind == lh::ItemKind::Carriable) { return false; }
    const size_t off = DescOffOf(H.item, H.kind);
    if (!off) { return false; }
    void* desc = static_cast<char*>(H.item) + off;
    *id = SafeItemId(desc);
    *type = SafeDescType(desc);
    if (mesh && meshCap && g_getMeshName) { SafeMeshName(H.item, mesh, meshCap); }
    return *id != lh::kNoId;
}

void LidHandRequestUse(int side)
{
    if (side >= 0 && side <= 1) { InterlockedExchange(&g_useReq[side], 1); }
}

void* LidDropEntryAt(void* player, void* entry, int count, const float* W, char* out, size_t n)
{
    void* dropped = SafeDropItem(player, entry, count);
    if (!dropped) {
        sprintf_s(out, n, "the game's drop (+B9EEF0) %s - nothing dropped", g_dropItem ? "returned null / faulted" : "is OFF (code differs)");
        return nullptr;
    }
    const bool moved = W && SafeSetXform(dropped, W);
    float was = -1.0f;
    const bool zeroed = SafeZeroDropSpeed(dropped, &was);
    sprintf_s(out, n, "the game's drop -> dropped item %p, %s, flight speed %.2f -> %s", dropped,
              moved ? "moved to the hand" : "*** left where the game dropped it ***", was, zeroed ? "0 (it falls)" : "*** NOT zeroed ***");
    return dropped;
}

void* LidTossEntry(void* player, void* entry, int count, const float* W, const float vel[3], char* out, size_t n)
{
    void* dropped = SafeDropItem(player, entry, count);
    if (!dropped) {
        sprintf_s(out, n, "the game's drop (+B9EEF0) %s - nothing dropped", g_dropItem ? "returned null / faulted" : "is OFF (code differs)");
        return nullptr;
    }
    const bool moved = W && SafeSetXform(dropped, W);
    float was = -1.0f;
    const bool zeroed = SafeZeroDropSpeed(dropped, &was);
    const bool physOn = SafePhysicsOn(dropped);
    const bool ign = SafeIgnorePlayer(player, dropped);
    const bool velOk = physOn && SafeSetLinVel(dropped, vel);
    float rb[3] = { 0.0f, 0.0f, 0.0f };
    const bool rbOk = velOk && SafeGetLinVel(dropped, rb);
    sprintf_s(out, n, "dropped item %p %s | the game's toss %.2f -> %s | physics ON %s | player ignored %s | velocity (%.2f %.2f %.2f) %s, "
              "read back (%.2f %.2f %.2f) %s",
              dropped, moved ? "at the hand" : "*** NOT moved to the hand ***", was, zeroed ? "0" : "*** NOT zeroed ***",
              physOn ? "ok" : "*** NO ***", ign ? "ok" : "no", vel[0], vel[1], vel[2], velOk ? "set" : "*** NOT SET ***", rb[0], rb[1], rb[2],
              rbOk ? "ok" : "*** unreadable ***");
    return dropped;
}

// Stage 4 (test vest-23): a tossed item's world pose and velocity. Game thread.
bool LidObjWorld(void* obj, float out[12]) { return SafeGetXform(obj, out); }
bool LidObjWorldBox(void* obj, float out[6]) { return obj && g_getExtents && SafeBox(obj, out); }
bool LidObjGetVel(void* obj, float v[3]) { return obj && SafeGetLinVel(obj, v); }
// test 7 (dlvr_crash.log 19:56:22, 3x): the props' calm set a velocity on an object with no physics body - the game's setter read 0
// (caught). An object whose set faulted once is refused from then on (the last 16), so it faults once, not every update.
bool LidObjSetVel(void* obj, const float v[3])
{
    static void* s_bad[16] = {};
    static int s_next = 0;
    if (reinterpret_cast<uintptr_t>(obj) < 0x10000) { return false; }
    for (void* b : s_bad) { if (b == obj) { return false; } }
    if (SafeSetLinVel(obj, v)) { return true; }
    s_bad[s_next++ % 16] = obj;
    static LONG s_n = 0;
    // [PROBE: LIDHAND] gate=none  site=HEADSET  log-only=yes
    if (InterlockedIncrement(&s_n) <= 16) { LOG("lidhand: [SETVEL] *** object %p has no physics to move (the game's velocity set faulted) - refused from now on ***", obj); }
    return false;
}
bool LidObjIgnorePlayer(void* obj, float sec) { return SafeIgnoreFor(g_player, obj, sec); }

// Stab-and-stick (test vest-23): the entry dropped and placed at W with the game's toss zeroed, its physics NOT started (it is attached
// to a body bone next) and the player ignored. Game thread.
void* LidStickEntry(void* player, void* entry, const float* W, char* out, size_t n)
{
    void* dropped = SafeDropItem(player, entry, 1);
    if (!dropped) { sprintf_s(out, n, "the game's drop returned null / faulted"); return nullptr; }
    const bool moved = W && SafeSetXform(dropped, W);
    float was = -1.0f;
    const bool zeroed = SafeZeroDropSpeed(dropped, &was);
    const bool ign = SafeIgnorePlayer(player, dropped);
    sprintf_s(out, n, "dropped item %p %s | toss %.2f -> %s | player ignored %s", dropped, moved ? "at the hand" : "*** NOT moved ***", was,
              zeroed ? "0" : "*** NOT zeroed ***", ign ? "ok" : "no");
    return dropped;
}

bool LidHandCarrying(int side)
{
    if (!LidByHand || side < 0 || side > 1) { return false; }
    // set at the take, cleared in ReleaseItem (trace 20261120_1815); a fuse in the hand counts as carried - its weapon hidden, R2 /
    // the swing / the climb grab withheld as for a lid item (trace 20261204_1118)
    // a switch handle in the hand too (trace 20261209_1435, spec 4.5 note - the fuse precedent: weapon hidden, R2 / swing / climb withheld)
    return g_carried[side] != nullptr || FuseHandHolding(side) || SwitchHandHolding(side);
}

// ---- THE GRAVITY GLOVES' hand-offs (trace 20261221_1420; spec 2026-12-21-gravity-gloves-design §7 items 3 / 8) ----
int LidHandGloveClassify(void* obj, void* player, float box[6])
{
    (void)player;   // the carriable test is never asked: carriables are not the gloves' (Jay: "I don't agree with it being able to grab
                    // other objects")
    if (!LidByHand || g_ready != 1 || !obj || !box || IsVt(obj, g_vtContainer)) { return -1; }
    const int k = ItemKindOf(obj, nullptr);
    if (k < 0 || k == static_cast<int>(lh::ItemKind::Carriable)) { return -1; }
    return SafeBox(obj, box) ? k : -1;
}

bool LidHandGloveEligible(void* obj, int kind)
{
    if (!LidByHand || g_ready != 1 || !obj) { return false; }
    if (obj == g_carried[0] || obj == g_carried[1]) { return false; }   // the in-reach take's rule (trace 20261124_1950)
    if (ItemKindOf(obj, nullptr) != kind) { return false; }              // still the object it was published as
    if (kind == static_cast<int>(lh::ItemKind::Dropped)) {
        unsigned char flying = 0;                                         // a DroppedItem flying to a target is not taken
        return SafeReadByte(reinterpret_cast<uintptr_t>(obj) + kDropFlyingOff, &flying) && !flying;
    }
    if (kind == static_cast<int>(lh::ItemKind::Chest)) {
        uintptr_t owner = 0;                                              // a chest item only while its container is OPENED
        return ReadPtr(reinterpret_cast<uintptr_t>(obj) + kItemOwnerOff, &owner) && IsVt(reinterpret_cast<void*>(owner), g_vtContainer) &&
               State(reinterpret_cast<void*>(owner)) == kStateOpened;
    }
    return kind == static_cast<int>(lh::ItemKind::Spawner);
}

bool LidHandGloveTake(int side, void* obj, int kind, double flightMs)
{
    if (!LidByHand || g_ready != 1 || side < 0 || side > 1 || !obj) { return false; }
    const HandState& H = g_hand[side];
    if (H.item || H.lid >= 0 || g_gloveTake[side] || g_catchTake[side]) { return false; }
    // the kind, flight and result first, the pointer LAST and fenced (PHYSICS R3, round 17): a reader that sees the pointer sees its kind
    g_gloveKind[side] = kind;
    g_gloveFlightMs[side] = flightMs;
    g_gloveResult[side] = 0;
    g_gloveWhy[side] = nullptr;
    InterlockedExchangePointer(&g_gloveTake[side], obj);
    return true;
}

int LidHandGloveResult(int side, const char** why)
{
    if (side < 0 || side > 1) { return 0; }
    const int r = g_gloveResult[side];
    if (why) { *why = g_gloveWhy[side] ? g_gloveWhy[side] : ""; }
    g_gloveResult[side] = 0;
    return r;
}

bool LidHandObjIdentity(void* obj, int* id, bool* dying)
{
    if (!LidByHand || g_ready != 1 || !id || !dying) { return false; }
    return ObjIdentity(obj, id, dying);
}

const char* LidHandKindName(int kind)
{
    return kind >= 0 && kind <= static_cast<int>(lh::ItemKind::Carriable) ? KindName(static_cast<lh::ItemKind>(kind)) : "?";
}

bool LidHandIsCarriable(void* obj)
{
    // the vtables are written once before g_ready = 1 (Ready); IsVt reads the object's first qword, guarded (trace 20261126_1815)
    if (!LidByHand || g_ready != 1 || !obj) { return false; }
    return IsVt(obj, g_vtExploding) || IsVt(obj, g_vtHeavy) || IsVt(obj, g_vtHeavySpawner);
}

void* LidHandCarriedItem(int side)
{
    if (!LidByHand || side < 0 || side > 1) { return nullptr; }
    return g_carried[side];   // the AFW mask's carried loot (trace 20261124_1925)
}

int LidHandPoseRow(int side)
{
    if (!LidByHand || side < 0 || side > 1) { return -1; }
    const LONG r = g_poseRow[side];   // set at the take after g_carried, -1 before g_carried clears (trace 20261120_2057)
    if (r >= 0 && r < kLidPoseCount) { return static_cast<int>(r); }
    // STEP 2 W3 (trace 20261211_1530): the left-wielded weapon's grip row - Jay's approved left carry fingers. COST: two loads.
    if (side == 1) {
        const int w = WieldLeftRow();
        if (w >= 0 && w < kLidPoseCount) { return w; }
    }
    // WEAPONS UL1 (uv_lamp_wrap, on since round 19): the UV lamp in the hand takes the game's baton grip (uvwrap_logic.h) - the fingers
    // round its 0.03 m barrel instead of Jay's closed fist through it. Looked up once by name; missing -> today's fist, named once.
    if (UvLampWrap && UvLampInHand && UvLampHeldBy() == side) {
        static const int s_uvRow = lh::PoseFind(kLidPoseNames.n, kLidPoseCount, uvwrap::kGripRow);
        static LONG s_uvSaid = 0;
        if (InterlockedIncrement(&s_uvSaid) == 1) {
            LOG("lidhand: [UVLAMP] WRAP GRIP - the lamp in the hand takes pose row %d (%s, the game's baton grip): the fingers round the barrel%s",
                s_uvRow, uvwrap::kGripRow, s_uvRow < 0 ? " *** NOT IN THE TABLE - Jay's closed fist as before ***" : "");
        }
        if (s_uvRow >= 0) { return s_uvRow; }
    }
    // a fuse in the hand: Jay's posed fuse grip (row dlvr_fuse_hold, trace 20261209_1950; was food_cans_a, trace 20261204_1118), looked
    // up once by name in this TU's table; missing -> -1 (the game's fingers), named once
    if (!FuseHandHolding(side)) { return -1; }
    static const int s_fuseRow = lh::PoseFind(kLidPoseNames.n, kLidPoseCount, "dlvr_fuse_hold");
    static LONG s_said = 0;
    if (InterlockedIncrement(&s_said) == 1) {
        // [PROBE: FUSEHAND] gate=lid_by_hand  site=HEADSET  log-only=no
        LOG("lidhand: [FUSEHAND] FUSE GRIP - a fuse in the hand takes pose row %d (dlvr_fuse_hold, Jay's fuse grip)%s", s_fuseRow,
            s_fuseRow < 0 ? " *** NOT IN THE TABLE - the game's fingers ***" : "");
    }
    return s_fuseRow;
}

bool LidHandFuseHold(int side, float rel[12])
{
    if (!LidByHand || side < 0 || side > 1) { return false; }
    // the fuse's frame in the drawn socket frame for this side (trace 20261209_1950) - the take's own unpacking (:2392-2396)
    static const int s_row = lh::PoseFind(kLidPoseNames.n, kLidPoseCount, "dlvr_fuse_hold");
    if (s_row < 0) { return false; }
    const LidPoseRow& PR = kLidPoses[s_row];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { rel[4 * r + c] = PR.relR[side][3 * r + c]; }
        rel[4 * r + 3] = PR.relT[side][r];
    }
    return true;
}

bool LidHandRowHold(const char* mesh, int side, float rel[12])
{
    if (!LidByHand || !mesh || side < 0 || side > 1) { return false; }
    const int row = lh::PoseFind(kLidPoseNames.n, kLidPoseCount, mesh);
    if (row < 0) { return false; }
    const LidPoseRow& PR = kLidPoses[row];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { rel[4 * r + c] = PR.relR[side][3 * r + c]; }
        rel[4 * r + 3] = PR.relT[side][r];
    }
    return true;
}

bool LidHandPoseData(int row, int side, const float (**pin)[9], const float (**pinT)[3], const float (**rest)[9],
                     const char* const** names, const char** mesh)
{
    if (row < 0 || row >= kLidPoseCount || side < 0 || side > 1) { return false; }
    *pin = kLidPoses[row].pin[side];
    *pinT = kLidPoses[row].pinT[side];
    *rest = kLidPinRest[side];
    *names = kLidPinName[side];
    *mesh = kLidPoses[row].mesh;
    return true;
}

int LidHandPinCount() { return kLidPinCount; }

void LidHandForceTake(int side, void* item)
{
    if (side < 0 || side > 1) { return; }
    g_forceTakeMs[side] = GetTickCount64();
    InterlockedExchangePointer(&g_forceTake[side], item);
}

bool LidHandWorldPos(int side, float out[3]) { return HandWorldPos(side, out); }
bool LidHandIsDroppedItem(void* obj) { return obj && g_vtDropped && IsVt(obj, g_vtDropped); }

int LidPlaceWorldItem(void* obj, const float m[12], bool physicsOff)
{
    if (!obj) { return 0; }
    if (!SafeSetXform(obj, m)) { return 0; }
    float was = 0.0f;
    SafeZeroDropSpeed(obj, &was);   // no flight from the spawn
    if (physicsOff && !SafePhysicsOff(obj)) { return 1; }
    return 2;
}

// STEP 2 W2 (trace 20261211_1530): the row's own mirror map T = rel_L x inv(rel_R) (both rigid, the drawn socket frame of each side).
// The exact mesh name first (rows named *_hq exist), else with a trailing "_hq" removed. False = no row (named by the caller).
// An event (once per item, ItemCtlPlace's item block) - never per frame.
bool LidHandWieldMap(const char* mesh, float T[12], int* rowOut)
{
    *rowOut = -1;
    if (!mesh || !*mesh) { return false; }
    int row = lh::PoseFind(kLidPoseNames.n, kLidPoseCount, mesh);
    if (row < 0) {
        char base[128];
        strncpy_s(base, sizeof(base), mesh, _TRUNCATE);
        char* dot = strrchr(base, '.');
        if (dot) { *dot = 0; }
        const size_t n = strlen(base);
        if (n > 3 && _stricmp(base + n - 3, "_hq") == 0) {
            base[n - 3] = 0;
            row = lh::PoseFind(kLidPoseNames.n, kLidPoseCount, base);
        }
        // RUN LW1 (trace 20261211_1530): a worn weapon's drawn mesh carries its wear stage, `<base>_dm_a` / `_dm_b` (INV-644: the same
        // item, element layouts identical to the base) - it takes its base's grip row (Jay: "it would use the default grip for its parent").
        const size_t m = strlen(base);
        if (row < 0 && m > 5 && _strnicmp(base + m - 5, "_dm_", 4) == 0) {
            base[m - 5] = 0;
            row = lh::PoseFind(kLidPoseNames.n, kLidPoseCount, base);
        }
    }
    if (row < 0) { return false; }
    const LidPoseRow& PR = kLidPoses[row];
    const float* rR = PR.relR[0];
    const float* tR = PR.relT[0];
    const float* rL = PR.relR[1];
    const float* tL = PR.relT[1];
    // inv(rel_R) = [rR^T | -rR^T tR]
    float iR[9], iT[3];
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { iR[3 * r + c] = rR[3 * c + r]; }
    }
    for (int r = 0; r < 3; ++r) { iT[r] = -(iR[3 * r] * tR[0] + iR[3 * r + 1] * tR[1] + iR[3 * r + 2] * tR[2]); }
    // T = [rL | tL] x [iR | iT]
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            T[4 * r + c] = rL[3 * r] * iR[c] + rL[3 * r + 1] * iR[3 + c] + rL[3 * r + 2] * iR[6 + c];
        }
        T[4 * r + 3] = rL[3 * r] * iT[0] + rL[3 * r + 1] * iT[1] + rL[3 * r + 2] * iT[2] + tL[r];
    }
    *rowOut = row;
    return true;
}

bool LidHandRightRel(const char* mesh, float rel[12])
{
    float T[12];
    int row = -1;
    if (!LidHandWieldMap(mesh, T, &row) || row < 0) { return false; }
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { rel[4 * r + c] = kLidPoses[row].relR[0][3 * r + c]; }
        rel[4 * r + 3] = kLidPoses[row].relT[0][r];
    }
    return true;
}

}  // namespace dlvr
