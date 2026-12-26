// vest.cpp - see vest.h. The chest vest (Jay after test two-hand-7: "Vest slot are free ... A model of the item will be viewable at all
// time ... Medikits ... pull the trigger to use ... Booster ... trigger at the mouth ... snack / drink brought to the mouth ... throwing
// knives, stars, firecrackers, grenades, mines ... grabbed from the holster and instantly thrown").
// Game facts used (gamedll 97046bba, the Steam build every other RVA here is from):
//   - the selected quick item: [player+11096] (override), else the quick row [player+11048][24 * [player+11088]] (throwable.cpp INV-569)
//   - +BDD850(player, item): the game's own "select this equipment" - checks +BEFD70(player, item+88) and the desc's vfunc +0xC58, then
//     writes the override [player+0x2B58] (disassembled 2026-12-11). The throw controller and use-equipment read that selection.
//   - heal = D-pad down (0x40) on the pad bytes (the left-chest heal holster's tap); use equipment = L2 (inputs_pad.scr USE_EQUIPEMENT).
//   - item type: desc (item+88) vfunc +448; medkit = 2 (boneblend heal latch, ItemDescMedkit); throwables = +BDD9B0's own mask.
//   - ItemID: desc vfunc +432 -> const int* (lidhand SafeItemId).
#include "vest.h"
#include "holsterkeep.h"

#include "bodygrab.h"    // BodyGrabObjectsNear (the UV lamp probe)
#include "boneblend.h"   // BowItemElemId, BowItemElemWorld, ItemMeshName
#include "camhook.h"     // BoneProbeCapturedModel
#include "controllers.h"
#include "fistswap.h"    // FistSwapHandEmpty
#include "handcarry.h"
#include "headpose.h"
#include "handpass.h"    // HandPassKeepsPress - WEAPONS HP3
#include "holster.h"     // VestHandLocal, HolsterHipTapMs
#include "lidhand.h"     // LidInvList, LidHandCarrying
#include "neareyes.h"
#include "promptquad.h"
#include "rtticam.h"     // RttiClassNameOf
#include "throwable.h"
#include "uvlamp_logic.h"
#include "uvwrap_logic.h"   // WEAPONS UL1: the lamp in the baton grip
#include "weaponholster_logic.h"   // test 33: the pistol slots that share vest spots
#include "../common/log.h"

#include "armory_logic.h"   // FakeFirecrackerId

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#define LOG(...) ::dlvr::LogTo("dlvr_ovr2xr.log", __VA_ARGS__)

namespace dlvr {
extern float LeftWeaponRot[3];   // fistswap.cpp - left_weapon_rot_* (the left copy of a vest item takes it, test vest-25)

bool  VestEnable = true;
float BowBackSlant = 0.30f;   // bow_back_slant - test vest-23: a shouldered bow / the quiver slants this much across the back (0 = straight down)
float BowBackDrop = 0.20f;    // bow_back_drop - a shouldered bow's grip sits this far (m) below the shoulder slot
int   QuiverAxis = 2;         // quiver_axis - the arrow mesh's long axis: 0 X, 1 Y, 2 Z
bool  QuiverFlip = false;     // quiver_flip - the arrows point the other way (tips up)
float QuiverDrop = 0.18f;     // quiver_drop - the quiver's centre this far (m) below the shoulder slot
bool  VestInstantThrow = true;   // vest_instant_throw - test vest-19: a picked-up throwable is readied in that hand at once
float VestSpread = 0.10f;
float VestTopY = -0.30f;
float VestRowGap = 0.15f;
float VestFrontZ = -0.12f;
float VestSlotOff[7][3] = {};
bool  UvLampEnable = true;
bool  UvLampProbe = false;    // UL1c: off - it answered its question (no light object to move; the beam follows the look pitch)
bool  UvLampMoveTry = false;
bool  UvLampFlip = false;
bool  UvLampWrap = true;    // uv_lamp_wrap (WEAPONS UL1, on since round 19): the lamp in the game's baton grip, the fingers round the barrel
bool  UvLampInHand = true;   // uv_lamp_in_hand (Jay test 8: "an option to use the headlamp UV light, or a handheld UV light")
float UvLampReach = 0.11f;
float UvLampTilt = uvlamp::kTiltDeg;
float UvLampOff[3] = {};

void VestSlotGridCentre(int i, float out[3])
{
    out[0] = (i & 1) ? VestSpread : -VestSpread;
    out[1] = VestTopY - (i >= 2 ? VestRowGap : 0.0f);
    out[2] = VestFrontZ;
}

void VestSlotCentre(int i, float out[3])
{
    VestSlotGridCentre(i, out);
    const int j = i >= 0 && i < 7 ? i : 0;   // 7 slots (4 the waist pouch, 5 / 6 the belts): `i & 3` aliased the pouch onto slot 0's offset
    for (int k = 0; k < 3; ++k) { out[k] += VestSlotOff[j][k]; }
}
float VestRadius = 0.07f;
float VestMedkitTiltDeg = 90.0f;   // vest_medkit_tilt_deg (SlotRel)
float VestMedkitInM = 0.04f;       // vest_medkit_in_m
float VestMouthRadius = 0.12f;
int   VestMedkitHoldMs = 300;

namespace {

constexpr int kSlots = 7;   // 0..3 the chest, 4 the waist pouch (medkits - Jay after test vest-11), 5 / 6 the left / right belt (test 33)
constexpr uintptr_t kSelEquipRva = 0xBDD850;
const unsigned char kSelEquipBytes[21] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20,
                                           0x48, 0x8B, 0xFA, 0x48, 0x8B, 0xF1 };
constexpr size_t kSelOverrideOff = 11096, kSelSlotOff = 11088, kSlotCountOff = 11056, kSlotArrayOff = 11048, kSlotStride = 24;
constexpr int kMedkitType = 2, kBoosterType = 3, kHookType = 47;
const char* const kSlotNames[kSlots] = { "upper left", "upper right", "lower left", "lower right", "waist pouch", "left belt", "right belt" };

enum Kind { kNone = 0, kMedkit, kFood, kBooster, kThrowable };
const char* KindName(int k)
{
    switch (k) {
    case kMedkit: return "medkit";
    case kFood: return "snack/drink";
    case kBooster: return "booster";
    case kThrowable: return "throwable";
    default: return "none";
    }
}
const char* DefaultMesh(int k)
{
    switch (k) {
    case kMedkit: return "loot_ok_first_aid_a.msh";
    case kThrowable: return "wn_petard_a.msh";
    case kBooster: return "plastic_bottle_a.msh";
    default: return "loot_ok_sugar_a.msh";
    }
}

struct Slot {
    int id = -1;
    int kind = kNone;
    int type = -1;
    char mesh[128] = {};
    float rel[12] = {};
    bool relOk = false;
    char visMesh[128] = {};  // the mesh vis was CREATED with (test vest-11: a set-mesh on a live copy did not change it)
    PromptModel vis;
    HandCarry carry;
    bool want = false;       // the model should be visible
    bool shown = false;      // what was last applied
    NearEyes eyes;           // M6: so near the eyes that the view would cut it open
    uintptr_t entry = 0;     // an inventory entry of this ID (latest snapshot)
    int count = 0;           // total of this ID (latest snapshot)
    int zeroReads = 0;
};
Slot g_slots[kSlots];

struct HandVis {
    char visMesh[128] = {};
    PromptModel vis;
    HandCarry carry;
    bool shown = false;
};
HandVis g_handVis[2];

enum HandState { kIdle = 0, kHolding, kThrowing, kConsuming, kCarryTaking };
struct HandCtl {
    int state = kIdle;
    int slot = -1;
    int id = -1;             // the item being used (a slot's, or a carried loose item's)
    int kind = kNone;
    ULONGLONG t0 = 0, trigSince = 0, mouthSince = 0;
    bool trigWas = false;
    bool sawBusy = false;
    int countBefore = 0;
    char meshBefore[2][128] = {};
    LONG seenSeq = 0;
    char carryMesh[128] = {};   // test vest-19: a picked-up throwable's model (it has no slot)
    bool healRetried = false;   // test vest-21: a medkit heal not begun within 1.5 s is sent once more
    float healthBefore = -1.0f;
    bool inertDrop = false;     // test vest-23: an unactivated explosive was let go - dropped inert once the throw layer is idle
};
HandCtl g_ctl[2];

// pad -> game: one grip press at a slot
struct PadEvt { volatile LONG seq = 0; volatile LONG zone = -1; volatile LONG trig = 0; };
PadEvt g_evt[2];
// game -> pad
volatile LONG g_slotIdV[kSlots] = { -1, -1, -1, -1, -1, -1, -1 };
volatile LONG g_handEmptyV[2] = { 0, 0 };
volatile LONG g_busyV[2] = { 0, 0 };
volatile LONG64 g_healUntil = 0, g_useUntil = 0;
void* volatile g_throwEntryV = nullptr;
volatile LONG g_throwHandV = 0;   // test vest-16: the hand that drew the live vest throwable (0 right, 1 left)
// lidhand -> game tick (same thread): a stow at a slot
struct StowEvt { bool pending = false; int hand = 0, zone = -1, id = -1; char mesh[128] = {}; };
StowEvt g_stow;
// lidhand -> game tick (same thread): the carried item the vest asked to use was taken
struct TakenEvt { bool pending = false; uintptr_t entry = 0; };
TakenEvt g_taken[2];
// a carried loose item's gesture state (per hand)
struct CarryGesture { void* item = nullptr; int id = -1, type = -1, kind = kNone; ULONGLONG mouthSince = 0, trigSince = 0; bool trigWas = false;
                      char mesh[128] = {}; };
CarryGesture g_cg[2];

uintptr_t g_player = 0;
ULONGLONG g_levelMs = 0;   // when this player / level was first seen
void* g_level = nullptr;

struct Learned { int id; char mesh[128]; };
Learned g_learned[64];
int g_nLearned = 0;

const char* LearnedMesh(int id)
{
    for (int i = 0; i < g_nLearned; ++i) { if (g_learned[i].id == id) { return g_learned[i].mesh; } }
    return nullptr;
}

template <class T> bool Rd(uintptr_t a, T& v)
{
    __try { v = *reinterpret_cast<const T*>(a); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int ItemTypeOf(uintptr_t item)
{
    if (!item) { return -1; }
    __try {
        const uintptr_t desc = item + 88;
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(desc);
        if (!vt || !vt[448 / 8]) { return -1; }
        return reinterpret_cast<int(__fastcall*)(uintptr_t)>(vt[448 / 8])(desc);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

int ItemIdOf(uintptr_t item)
{
    if (!item) { return -1; }
    __try {
        const uintptr_t desc = item + 88;
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(desc);
        if (!vt || !vt[432 / 8]) { return -1; }
        const int* p = reinterpret_cast<const int*(__fastcall*)(uintptr_t)>(vt[432 / 8])(desc);
        return p ? *p : -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// +BDD9B0's own throwable mask (throwable.cpp IsThrowableType).
bool IsThrowableType(int type)
{
    const unsigned t = static_cast<unsigned>(type);
    if (t <= 0x2F && ((0xFF00FE004000ull >> t) & 1ull)) { return true; }
    const unsigned u = t - 117u;
    return u <= 6u && ((75u >> u) & 1u) != 0;
}

bool ContainsI(const char* s, const char* sub)
{
    if (!s || !sub) { return false; }
    const size_t n = strlen(sub);
    for (; *s; ++s) { if (_strnicmp(s, sub, n) == 0) { return true; } }
    return false;
}

int ClassifyDesc(uintptr_t desc, int type, const char* mesh, char* cls, size_t clsCap)
{
    cls[0] = 0;
    RttiClassNameOf(desc, cls, clsCap);
    // healing: the first-aid kit is a medkit (trigger); food (loot_food_a) is eaten at the mouth. Test vest-19 fix: this compared the item
    // TYPE with the Kind enum (kMedkit = 1, the healing type is 2), so every medkit / food item on a slot was refused - Jay: "Medkits would
    // not stick, and instead disappeared, seemingly into the inventory".
    if (type == kMedkitType) {
        return mesh && (ContainsI(mesh, "first_aid") || ContainsI(mesh, "medkit") || ContainsI(mesh, "med_kit")) ? kMedkit
               : (mesh ? kFood : kMedkit);
    }
    if (type != kHookType && IsThrowableType(type)) { return kThrowable; }
    if (type == kBoosterType) { return kBooster; }   // potions / injectors (test vest-18: lab_bottle_b type 3 was refused)
    if (ContainsI(cls, "boost") || ContainsI(mesh, "boost") || ContainsI(mesh, "inhal")) { return kBooster; }
    return kNone;   // not a known consumable (crafting parts, valuables): Assign refuses it
}
int Classify(uintptr_t item, int type, const char* mesh, char* cls, size_t clsCap) { return ClassifyDesc(item + 88, type, mesh, cls, clsCap); }

uintptr_t SelectedEquip(uintptr_t pl)
{
    uintptr_t item = 0;
    if (!Rd(pl + kSelOverrideOff, item)) { return 0; }
    if (item) { return item; }
    uint32_t slot = 0, n = 0;
    uintptr_t row = 0;
    if (!Rd(pl + kSelSlotOff, slot) || !Rd(pl + kSlotCountOff, n) || slot >= n || !Rd(pl + kSlotArrayOff, row) || !row) { return 0; }
    return Rd(row + kSlotStride * slot, item) ? item : 0;
}

// Is this inventory entry on the game's quick-item row (the utility menu)? -1 = the row is unreadable.
int InQuickRow(uintptr_t pl, uintptr_t entry)
{
    uint32_t n = 0;
    uintptr_t row = 0;
    if (!Rd(pl + kSlotCountOff, n) || !Rd(pl + kSlotArrayOff, row) || !row || n > 64) { return -1; }
    for (uint32_t i = 0; i < n; ++i) {
        uintptr_t it = 0;
        if (Rd(row + kSlotStride * i, it) && it == entry) { return 1; }
    }
    return 0;
}

bool SelectEquip(uintptr_t pl, uintptr_t entry)
{
    static int verified = 0;   // 0 unknown, 1 ok, -1 refused for the session
    const HMODULE gd = GetModuleHandleA("gamedll_x64_rwdi.dll");
    if (!gd || !entry || verified < 0) { return false; }
    const uintptr_t fn = reinterpret_cast<uintptr_t>(gd) + kSelEquipRva;
    if (verified == 0) {
        bool same = false;
        __try { same = memcmp(reinterpret_cast<const void*>(fn), kSelEquipBytes, sizeof(kSelEquipBytes)) == 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { same = false; }
        verified = same ? 1 : -1;
        LOG("[VEST] equipment select +BDD850 %s", same ? "verified" : "*** BYTES DIFFER - vest draws / uses REFUSED this session ***");
        if (!same) { return false; }
    }
    __try { reinterpret_cast<void(__fastcall*)(uintptr_t, uintptr_t)>(fn)(pl, entry); }
    __except (EXCEPTION_EXECUTE_HANDLER) { LOG("[VEST] equipment select FAULTED"); return false; }
    if (SelectedEquip(pl) == entry) { return true; }
    // Test vest-11: the molotov (type 28) and throwing stars (type 40) - and once the firecracker - were refused here. +BDD850 writes
    // only when +BEFD70 passes: +BC2A40(player, desc) (a blocked-ID list, skill / state tests), then desc vfunc +0xD10, then +0xC58.
    // Which one said no is logged, then the selection is written the way +BDD850 itself writes it ([player+0x2B58] = item).
    int c1 = -1, c2 = -1, c3 = -1;
    const uintptr_t desc = entry + 88;
    __try {
        c1 = reinterpret_cast<bool(__fastcall*)(uintptr_t, uintptr_t)>(reinterpret_cast<uintptr_t>(gd) + 0xBC2A40)(pl, desc) ? 1 : 0;
        const auto vt = *reinterpret_cast<const uintptr_t* const*>(desc);
        c2 = reinterpret_cast<bool(__fastcall*)(uintptr_t)>(vt[0xD10 / 8])(desc) ? 1 : 0;
        c3 = reinterpret_cast<bool(__fastcall*)(uintptr_t)>(vt[0xC58 / 8])(desc) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    bool forced = false;
    __try { *reinterpret_cast<volatile uintptr_t*>(pl + kSelOverrideOff) = entry; forced = true; }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
    LOG("[VEST] the game's select refused item %p (type %d): can-use +BC2A40 %d, desc +0xD10 %d, desc +0xC58 %d (1 = passed) -> "
        "selection %s", reinterpret_cast<void*>(entry), ItemTypeOf(entry), c1, c2, c3, forced ? "WRITTEN directly" : "*** write FAULTED ***");
    return forced && SelectedEquip(pl) == entry;
}

// THE GAME'S OWN QUICK ITEM (test 48: "Something also broke the grapple temporarily"): the throw and the use need our item selected. A throw makes the game go
// back to the hook by itself; a grenade put back on the vest, dropped or never readied stayed selected, and the left bumper asked for IT: 20 presses in a
// row did nothing. What was selected before ours is remembered here and selected again once the hands are done (SelectionBack, the game tick).
struct Quick { int ours = -1, before = -1; bool use = false; ULONGLONG idle = 0; } g_quick;
// Test 2 (physics fork): the grappling hook is a special item with count 0 - not in the list RefreshInventory reads, so after a grenade
// from the vest the quick item stayed the grenade and the left bumper threw nothing. The hook's entry is kept when the game selects it
// (for this player only: a load makes a new player).
uintptr_t g_hookEntry = 0, g_hookPlayer = 0;
void NoteOurs(uintptr_t player, uintptr_t entry, bool use)
{
    const uintptr_t cur = SelectedEquip(player);
    const int id = cur ? ItemIdOf(cur) : -1;
    if (cur != entry && (g_quick.ours < 0 || id != g_quick.ours)) { g_quick.before = id; }   // (ours from a moment ago is not what the player chose)
    g_quick.ours = ItemIdOf(entry);
    g_quick.use = use;
    g_quick.idle = 0;
}

// --- inventory ---
uintptr_t g_invE[512];
int g_invId[512], g_invN[512];
int g_invCount = -1;
ULONGLONG g_invAt = 0;

bool RefreshInventory()
{
    g_invCount = LidInvList(g_invE, g_invId, g_invN, 512);
    g_invAt = GetTickCount64();
    if (g_invCount < 0) { return false; }
    for (Slot& s : g_slots) {
        if (s.id < 0) { continue; }
        int total = 0;
        uintptr_t entry = 0;
        for (int i = 0; i < g_invCount; ++i) {
            if (g_invId[i] == s.id && g_invN[i] > 0) { total += g_invN[i]; if (!entry) { entry = g_invE[i]; } }
        }
        s.count = total;
        s.entry = entry;
    }
    return true;
}

// Type 2 is "healing": first-aid kits AND food. Pass 1 takes a kit known by its model (or ID 463, the medkit seen in test 2's snapshot);
// pass 2 any type-2 entry not known to be food (an unlearned one classifies as a medkit anyway).
uintptr_t FirstMedkit(int* id)
{
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < g_invCount; ++i) {
            if (g_invN[i] <= 0 || ItemTypeOf(g_invE[i]) != kMedkitType) { continue; }
            const char* m = LearnedMesh(g_invId[i]);
            const bool kit = g_invId[i] == 463 || (m && (ContainsI(m, "first_aid") || ContainsI(m, "medkit") || ContainsI(m, "med_kit")));
            if (pass == 0 ? kit : !m || kit) { *id = g_invId[i]; return g_invE[i]; }
        }
    }
    return 0;
}

int CountOf(int id)
{
    int t = 0;
    for (int i = 0; i < g_invCount; ++i) { if (g_invId[i] == id && g_invN[i] > 0) { t += g_invN[i]; } }
    return t;
}
uintptr_t EntryOf(int id)
{
    for (int i = 0; i < g_invCount; ++i) { if (g_invId[i] == id && g_invN[i] > 0) { return g_invE[i]; } }
    return 0;
}

// Test 10: after a level change the hook's old entry is dead and it is not in the inventory list (count 0): test 8 "nothing to go back to"
// twice, the quick item the UV lamp. The game's own quick row holds it.
uintptr_t HookInRow(uintptr_t pl)
{
    uint32_t n = 0;
    uintptr_t row = 0;
    if (!Rd(pl + kSlotCountOff, n) || !Rd(pl + kSlotArrayOff, row) || !row || n > 64) { return 0; }
    for (uint32_t i = 0; i < n; ++i) {
        uintptr_t it = 0;
        if (Rd(row + kSlotStride * i, it) && it && ItemTypeOf(it) == kHookType) { return it; }
    }
    return 0;
}
uintptr_t FindHook(uintptr_t pl)
{
    for (int i = 0; i < g_invCount; ++i) { if (ItemTypeOf(g_invE[i]) == kHookType) { return g_invE[i]; } }
    if (const uintptr_t h = HookInRow(pl)) { return h; }
    return g_hookEntry && g_hookPlayer == pl && ItemTypeOf(g_hookEntry) == kHookType ? g_hookEntry : 0;
}
// game tick: the UV lamp is the quick item and no hand holds it (a load, or the game going back to it after a throw) -> the hook. The lamp
// lives on the collarbone; the bumper is the grapple.
void LampNeverStays(uintptr_t player, bool handsIdle, ULONGLONG now)
{
    static ULONGLONG s_since = 0, s_next = 0;
    static int s_fails = 0;
    const uintptr_t cur = SelectedEquip(player);
    if (!UvLampEnable || g_quick.ours >= 0 || !handsIdle || ThrowableBusy() || ThrowableHoldsL2() || !cur || ItemIdOf(cur) != 453) { s_since = 0; return; }
    if (!s_since) { s_since = now; return; }
    if (now - s_since < 600 || now < s_next) { return; }
    s_next = now + 2000;
    RefreshInventory();
    const uintptr_t hook = FindHook(player);
    if (!hook) {
        if (++s_fails <= 5) { LOG("[VEST] GRAPPLE NOT FOUND: the UV lamp is the quick item and there is no grappling hook in the inventory or on the quick row (not owned yet?)"); }
        return;
    }
    const bool ok = SelectEquip(player, hook);
    LOG("[VEST] GRAPPLE BACK: the UV lamp had stayed the quick item with no hand on it -> the GRAPPLING HOOK (item ID %d) - %s", ItemIdOf(hook), ok ? "ok" : "*** not taken ***");
}

// game tick: our item is still selected and no hand needs it any more -> what was selected before; that is gone: the hook.
void SelectionBack(uintptr_t player, bool handsIdle, ULONGLONG now)
{
    if (g_quick.ours < 0) { return; }
    if (!handsIdle || ThrowableBusy() || ThrowableHoldsL2()) { g_quick.idle = 0; return; }
    if (!g_quick.idle) { g_quick.idle = now; return; }
    if (now - g_quick.idle < (g_quick.use ? 2500u : 400u)) { return; }   // the game may still be eating / injecting
    const uintptr_t cur = SelectedEquip(player);
    const int ours = g_quick.ours, before = g_quick.before;
    const bool still = cur && ItemIdOf(cur) == ours;
    g_quick = Quick{};
    if (!still || ours == before) { return; }   // the game or the player chose another one; or it was the player's own choice
    RefreshInventory();
    // test 5 (Jay: "a continuous grapple hook issue where it disables itself for a while"): 28 times the quick item went back to the UV
    // lamp (453) - the lamp was the selection before (it is selected while it is taken), and then the grapple's button held the lamp.
    // The lamp lives on the collarbone: never go back to it; the grappling hook instead.
    uintptr_t back = before >= 0 && before != 453 ? EntryOf(before) : 0;
    if (!back) { back = FindHook(player); }
    if (!back) { const int n = InQuickRow(player, cur); LOG("[VEST] item ID %d stays the quick item: nothing to go back to (before it ID %d, on the row %d)", ours, before, n); return; }
    const bool ok = SelectEquip(player, back);
    LOG("[VEST] QUICK ITEM BACK: item ID %d -> ID %d (type %d%s) - %s", ours, ItemIdOf(back), ItemTypeOf(back), ItemTypeOf(back) == kHookType ? ", the GRAPPLING HOOK" : "",
        ok ? "ok" : "*** not taken ***");
}

// --- math (3x4 row-major, translation at 3 / 7 / 11) ---
void Mul34(const float a[12], const float b[12], float o[12])
{
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            o[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c];
        }
        o[r * 4 + 3] = a[r * 4] * b[3] + a[r * 4 + 1] * b[7] + a[r * 4 + 2] * b[11] + a[r * 4 + 3];
    }
}
bool Inv34(const float m[12], float o[12])
{
    const float a = m[0], b = m[1], c = m[2], d = m[4], e = m[5], f = m[6], g = m[8], h = m[9], i = m[10];
    const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    const float det = a * A + b * B + c * C;
    if (std::fabs(det) < 1e-8f) { return false; }
    const float k = 1.0f / det;
    o[0] = A * k; o[1] = -(b * i - c * h) * k; o[2] = (b * f - c * e) * k;
    o[4] = B * k; o[5] = (a * i - c * g) * k; o[6] = -(a * f - c * d) * k;
    o[8] = C * k; o[9] = -(a * h - b * g) * k; o[10] = (a * e - b * d) * k;
    for (int r = 0; r < 3; ++r) { o[r * 4 + 3] = -(o[r * 4] * m[3] + o[r * 4 + 1] * m[7] + o[r * 4 + 2] * m[11]); }
    return true;
}

int g_spine = -1, g_holder[2] = { -1, -1 }, g_handL = -1;
int g_pelvis = -1, g_lthigh = -1, g_rthigh = -1, g_neck = -1, g_refcam = -1;
// The body axes IN THE CHEST BONE's frame (columns: right, up, forward), latched from the skeleton: up = pelvis -> neck, right = left
// thigh -> right thigh, forward = their cross, signed toward the eyes (refcamera ahead of the neck). Fixed in the bone, so a slot rides
// the chest exactly as it bends and turns (climbing, crouching) and never the head.
float g_B[9] = {};
bool g_bOk = false;
volatile LONG g_wVersion = 1;    // the weapon slots' relation version (a latch or a slot move bumps it)
volatile LONG g_wDragV[2] = { -1, -1 }, g_wNearV[2] = { -1, -1 };   // the weapon-slot editor (BodyHolsterTick)
volatile float g_wDistV[2][8] = { { -1, -1, -1, -1, -1, -1, -1, -1 }, { -1, -1, -1, -1, -1, -1, -1, -1 } };   // weaponholster::kSlots
volatile LONG64 g_wDistMs = 0;
// slot defaults, body offsets from the chest bone: +X right, +Y up, +Z forward (metres). On the chest surface (Jay: "as close to the body
// model as possible"), two columns, two rows.
// + the WAIST POUCH (Jay after test vest-11: "move the medkits to a waist/hip holster ... slightly in front of the hip, but lower than the
// chest holsters, because its model takes up a lot of space"): the left front of the hip.
// + THE BELTS (test 33, Jay's J5: "a new holster on each hip, above the weapon hip holster ... pistols, or utility / throwable items"):
// at the waist on each side, above the thigh holsters and behind the pouch. A pistol (weapon slot 6 / 7) or a vest item sits there.
const float kDefaultOff[kSlots][3] = { { -0.09f, 0.00f, 0.19f }, { 0.09f, 0.00f, 0.19f }, { -0.09f, -0.14f, 0.19f }, { 0.09f, -0.14f, 0.19f },
                                       { -0.15f, -0.42f, 0.14f }, { -0.22f, -0.38f, 0.02f }, { 0.22f, -0.38f, 0.02f } };
// a slot's reach (test vest-11: the medkit missed by 8 - 10 cm at 0.07): the chest slots 0.09, the waist pouch 0.11
// Test vest-15 (Jay after test 14: "I am placing my hands directly on the object ... receiving the haptic feedback, but the grab ... is
// not working consistently"): the press reach was 0.09 m and a squeeze moves the tracked hand a few cm - the hand that buzzed was often
// out of the zone by the time the grip closed. The PRESS reach is now 0.12 (pouch 0.14) with a sticky exit (x kStickyExit) and a 350 ms
// grace after leaving; the put-back test of a drawn throwable keeps the old tight radius (SlotReachTight), so a throw made close to the
// chest is not taken for a put-back.
// Test 10 (Jay: "a ton of medkit grabs by accident ... shrink the medkit profile"): a slot with a medkit has a smaller reach, nearly no sticky
// exit and no grace after leaving, and its model on the body is kMedkitScale of its size (SlotRel; in the hand it keeps its own size).
constexpr float kMedkitScale = 0.6f, kMedkitReach = 0.10f;
bool SlotIsKit(int i) { return i >= 0 && i < kSlots && g_slots[i].id >= 0 && g_slots[i].kind == kMedkit; }
float SlotReach(int i) { return SlotIsKit(i) ? kMedkitReach : i == 4 ? 0.14f : i >= 5 ? 0.13f : 0.12f; }
float SlotReachTight(int i) { return i == 4 ? 0.11f : i >= 5 ? 0.10f : 0.09f; }
// test 33: a pistol holstered on the chest column / belt this vest slot shares - the slot is out of play (no zone, no stow, no edit)
bool SlotBlocked(int i)
{
    const int w = weaponholster::PistolSlotOfVest(i);
    return w >= 0 && WeaponSlotOccupied(w);
}
constexpr float kStickyExit = 1.5f;
float StickyExit(int i) { return SlotIsKit(i) ? 1.15f : kStickyExit; }
constexpr ULONGLONG kZoneGraceMs = 350;
// published by the game tick for the pad thread and lidhand
volatile LONG g_zoneV[2] = { -1, -1 }, g_nearV[2] = { -1, -1 }, g_editDragV[2] = { -1, -1 };
volatile LONG g_tightZoneV[2] = { -1, -1 };      // the old tight reach (the throwable put-back)
volatile LONG g_lastZoneV[2] = { -1, -1 };       // the last zone the hand was in, and when it left (the press grace)
volatile LONG64 g_lastZoneMs[2] = { 0, 0 };
volatile LONG g_selUnfitV = 0;                   // WEAPONS HL1: the selected quick item is one no vest slot takes (the grappling hook)
volatile LONG g_pressOwnedV[2] = { 0, 0 };       // VestPadOwns' verdict this press - holster.cpp keeps the left hip pouch off it
volatile LONG64 g_zoneMs[2] = { 0, 0 };
volatile float g_nearDistV[2] = { -1.0f, -1.0f };
volatile float g_handLocalV[2][3] = {};

void Norm3(float v[3])
{
    const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (n > 1e-6f) { v[0] /= n; v[1] /= n; v[2] /= n; }
}

// THE TORSO LIMIT (Jay: "I do not want the user to accidently stick a holster inside the body model ... slightly reactive to the
// model"): the torso as an elliptic cylinder about the chest bone (half-width 0.17, front 0.17 / back 0.06), a slot kept between just
// outside it and 15 cm off it, between 40 cm below and 20 cm above the chest bone. true = it moved the slot.
bool LimitToBody(float o[3])
{
    bool moved = false;
    const float yLo = -0.55f, yHi = 0.20f;   // down to the hip (the waist pouch)
    if (o[1] < yLo) { o[1] = yLo; moved = true; }
    if (o[1] > yHi) { o[1] = yHi; moved = true; }
    const float ax = 0.17f, az = 0.115f, z0 = 0.055f;
    float u = o[0] / ax, v = (o[2] - z0) / az;
    const float r = std::sqrt(u * u + v * v);
    const float rMin = 1.1f, rMax = 2.0f;
    if (r < 1e-4f) { u = 0.0f; v = rMin; moved = true; }
    else if (r < rMin) { u *= rMin / r; v *= rMin / r; moved = true; }
    else if (r > rMax) { u *= rMax / r; v *= rMax / r; moved = true; }
    o[0] = u * ax;
    o[2] = v * az + z0;
    return moved;
}

void SlotOff(int i, float o[3])
{
    for (int k = 0; k < 3; ++k) { o[k] = kDefaultOff[i][k] + VestSlotOff[i][k]; }
    LimitToBody(o);
}

bool ElemW(void* body, int id, float out[12]) { return id >= 0 && BowItemElemWorld(reinterpret_cast<uintptr_t>(body), id, out); }

bool BodyAxes(void* body)
{
    if (g_bOk) { return true; }
    static ULONGLONG lastTry = 0;
    const ULONGLONG nowMs = GetTickCount64();
    if (nowMs - lastTry < 500) { return false; }
    lastTry = nowMs;
    float S[12], P[12], LT[12], RT[12], N[12], RC[12], Si[12];
    if (!ElemW(body, g_spine, S) || !ElemW(body, g_pelvis, P) || !ElemW(body, g_lthigh, LT) || !ElemW(body, g_rthigh, RT) ||
        !ElemW(body, g_neck, N) || !Inv34(S, Si)) {
        return false;
    }
    float U[3] = { N[3] - P[3], N[7] - P[7], N[11] - P[11] };
    Norm3(U);
    float R[3] = { RT[3] - LT[3], RT[7] - LT[7], RT[11] - LT[11] };
    const float ru = R[0] * U[0] + R[1] * U[1] + R[2] * U[2];
    for (int k = 0; k < 3; ++k) { R[k] -= ru * U[k]; }
    Norm3(R);
    float F[3] = { U[1] * R[2] - U[2] * R[1], U[2] * R[0] - U[0] * R[2], U[0] * R[1] - U[1] * R[0] };
    Norm3(F);
    const char* signBy = "no eye reference - unsigned";
    if (ElemW(body, g_refcam, RC)) {
        const float e[3] = { RC[3] - N[3], RC[7] - N[7], RC[11] - N[11] };
        const float d = e[0] * F[0] + e[1] * F[1] + e[2] * F[2];
        if (d < 0.0f) { for (float& f : F) { f = -f; } }
        signBy = "the eyes (refcamera) ahead of the neck";
    }
    // world axes -> the chest bone's frame (rotation part of S^-1), re-normalised
    const float* w[3] = { R, U, F };
    for (int c = 0; c < 3; ++c) {
        float a[3];
        for (int r = 0; r < 3; ++r) { a[r] = Si[r * 4] * w[c][0] + Si[r * 4 + 1] * w[c][1] + Si[r * 4 + 2] * w[c][2]; }
        Norm3(a);
        for (int r = 0; r < 3; ++r) { g_B[r * 3 + c] = a[r]; }
    }
    const float sx = std::sqrt(S[0] * S[0] + S[4] * S[4] + S[8] * S[8]);
    // Test vest-11: one load latched forward BACKWARDS (the camera still in its death / load pose behind the neck) and the vest sat
    // behind the player for the rest of the session. The skeleton's bone axes never change, so the first latch of the session is
    // kept: a later one that turns forward by more than 60 degrees is thrown away (logged).
    static float s_B0[9];
    static bool s_have0 = false;
    if (s_have0) {
        const float dotF = g_B[2] * s_B0[2] + g_B[5] * s_B0[5] + g_B[8] * s_B0[8];
        const float dotU = g_B[1] * s_B0[1] + g_B[4] * s_B0[4] + g_B[7] * s_B0[7];
        if (dotF < 0.5f || dotU < 0.5f) {
            LOG("[VEST] body frame re-latch REJECTED (forward agrees %.2f, up %.2f with the session's first) - the first is kept", dotF, dotU);
            for (int k = 0; k < 9; ++k) { g_B[k] = s_B0[k]; }
        }
    } else {
        for (int k = 0; k < 9; ++k) { s_B0[k] = g_B[k]; }
        s_have0 = true;
    }
    g_bOk = true;
    InterlockedIncrement(&g_wVersion);
    LOG("[VEST] body frame LATCHED on the chest bone: right (%.2f %.2f %.2f) up (%.2f %.2f %.2f) forward (%.2f %.2f %.2f) in bone axes; "
        "forward signed by %s; chest bone scale %.3f", g_B[0], g_B[3], g_B[6], g_B[1], g_B[4], g_B[7], g_B[2], g_B[5], g_B[8], signBy, sx);
    return true;
}

// A slot's model relation on the chest bone: upright in the body axes, at the slot.
// Test vest-25 (Jay: "medkits stay horizontal, like they are sitting on the ground, when attached to a chest holster, taking up a lot
// of screen space. We need to have it mold to the body like other items, so it would be vertical"): the first-aid mesh is modelled
// lying flat (its lid up) - a medkit slot turns it VestMedkitTiltDeg about the body's right axis, so the lid faces out and the box
// stands flat against the chest / hip, and sits VestMedkitInM closer to the body.
void SlotRel(int i, float rel[12])
{
    float o[3];
    SlotOff(i, o);
    const bool kit = i >= 0 && i < kSlots && g_slots[i].id >= 0 && g_slots[i].kind == kMedkit;
    float R[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
    if (kit) {
        const float a = VestMedkitTiltDeg * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a);
        R[4] = c; R[5] = -s; R[7] = s; R[8] = c;   // Rx: the mesh's up -> the body's forward at 90
        o[2] -= VestMedkitInM;
        for (float& v : R) { v *= kMedkitScale; }
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            // [PROBE: VEST] gate=vest_enable  site=HEADSET  log-only=no
            LOG("[VEST] MEDKIT SMALL: the %s slot's medkit is drawn at %.0f %% of its size, reach %.2f m (was %.2f), no grace", kSlotNames[i],
                kMedkitScale * 100.0f, kMedkitReach, i == 4 ? 0.14f : i >= 5 ? 0.13f : 0.12f);
        }
    }
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            rel[r * 4 + c] = g_B[r * 3] * R[c] + g_B[r * 3 + 1] * R[3 + c] + g_B[r * 3 + 2] * R[6 + c];
        }
        rel[r * 4 + 3] = g_B[r * 3] * o[0] + g_B[r * 3 + 1] * o[1] + g_B[r * 3 + 2] * o[2];
    }
}

// The hand's drawn holder in body offsets (right / up / forward of the chest bone).
bool HandLocal(void* body, int h, float out[3])
{
    float S[12], H[12], Si[12];
    if (!g_bOk || !ElemW(body, g_spine, S) || !ElemW(body, g_holder[h], H) || !Inv34(S, Si)) { return false; }
    float p[3];
    for (int r = 0; r < 3; ++r) { p[r] = Si[r * 4] * H[3] + Si[r * 4 + 1] * H[7] + Si[r * 4 + 2] * H[11] + Si[r * 4 + 3]; }
    for (int c = 0; c < 3; ++c) { out[c] = g_B[c] * p[0] + g_B[3 + c] * p[1] + g_B[6 + c] * p[2]; }
    return true;
}

struct Marker { PromptModel vis; HandCarry carry; bool shown = false; };
Marker g_marker[kSlots];
void* g_bonesOf = nullptr;

// Test vest-9: looked up 7 ms after the body was captured, all -1 (its element map was not ready yet) - and the failure was cached
// for the session, so the vest never ran. A failure is retried every second; a success is kept until the body changes.
bool Bones(void* body)
{
    static ULONGLONG s_lastTry = 0;
    static int s_fails = 0;
    const bool have = g_spine >= 0 && g_holder[0] >= 0 && g_holder[1] >= 0;
    const ULONGLONG nowMs = GetTickCount64();
    if (body != g_bonesOf || (!have && nowMs - s_lastTry >= 1000)) {
        g_bonesOf = body;
        s_lastTry = nowMs;
        const uintptr_t b = reinterpret_cast<uintptr_t>(body);
        g_spine = BowItemElemId(b, "spine3");
        if (g_spine < 0) { g_spine = BowItemElemId(b, "spine2"); }
        g_holder[0] = BowItemElemId(b, "r_handholder");
        g_holder[1] = BowItemElemId(b, "l_handholder");
        g_handL = BowItemElemId(b, "l_hand");
        g_pelvis = BowItemElemId(b, "pelvis");
        g_lthigh = BowItemElemId(b, "l_thigh");
        g_rthigh = BowItemElemId(b, "r_thigh");
        g_neck = BowItemElemId(b, "neck");
        g_refcam = BowItemElemId(b, "refcamera");
        g_bOk = false;
        const bool ok = g_spine >= 0 && g_holder[0] >= 0 && g_holder[1] >= 0;
        if (ok || s_fails++ < 5 || s_fails % 30 == 0) {
            LOG("[VEST] body %p bones: spine %d, right holder %d, left holder %d%s", body, g_spine, g_holder[0], g_holder[1],
                ok ? " - READY" : " - not ready yet, retried every second");
        }
        if (ok) { s_fails = 0; }
    }
    return g_spine >= 0 && g_holder[0] >= 0 && g_holder[1] >= 0;
}

// Where the hand's holder sits in the chest bone's frame: the slot model is drawn exactly where (and as) the hand put it.
bool RelFromHand(void* body, int hand, float rel[12])
{
    float S[12], H[12], Si[12];
    const uintptr_t b = reinterpret_cast<uintptr_t>(body);
    if (!BowItemElemWorld(b, g_spine, S) || !BowItemElemWorld(b, g_holder[hand], H) || !Inv34(S, Si)) { return false; }
    Mul34(Si, H, rel);
    return true;
}

void ForgetVisual(PromptModel& v, HandCarry& c, const char* why)
{
    if (c.active && PromptModelAlive(v)) {
        PromptModelSetVisible(v, false);
        if (!HandCarryReleaseWorld(c, nullptr, why)) { v = {}; }
    } else if (c.active) {
        HandCarryForget(c, why);
    }
}

void ClearSlot(int z, const char* why)
{
    Slot& s = g_slots[z];
    ForgetVisual(s.vis, s.carry, why);
    if (s.vis.object && PromptModelAlive(s.vis)) { PromptModelSetVisible(s.vis, false); }
    const PromptModel keep = s.vis;   // the level object is reused by the next assignment
    char keepMesh[128];
    strncpy_s(keepMesh, s.visMesh, _TRUNCATE);   // so a same-mesh reuse does not make (and leak) a new copy
    s = Slot{};
    s.vis = keep;
    strncpy_s(s.visMesh, keepMesh, _TRUNCATE);
    InterlockedExchange(&g_slotIdV[z], -1);
}

bool MakeSlotVisual(int z, void* body)
{
    Slot& s = g_slots[z];
    if (s.id < 0 || !s.relOk) { return false; }
    if (s.vis.object && !PromptModelAlive(s.vis)) { s.vis = {}; }
    if (s.vis.object && strcmp(s.visMesh, s.mesh) != 0) {   // another item's copy: a new copy for this mesh (the old one hidden, let go)
        PromptModelSetVisible(s.vis, false);
        if (s.carry.active) { HandCarryReleaseWorld(s.carry, nullptr, "vest slot model changes item"); }
        s.vis = {};
    }
    if (!s.vis.object) { strncpy_s(s.visMesh, s.mesh, _TRUNCATE); }
    if ((!s.vis.object && !PromptModelCreate(reinterpret_cast<void*>(g_player), s.mesh, s.vis)) || !PromptModelSetMesh(s.vis, s.mesh)) {
        LOG("[VEST] slot %d (%s) model %s could not be created", z, kSlotNames[z], s.mesh);
        s.vis = {};
        return false;
    }
    if (!s.carry.active) {
        void* copy = static_cast<char*>(s.vis.object) - 40;
        if (!HandCarryTakeWorld(s.carry, copy, body, g_spine, s.rel)) {
            LOG("[VEST] slot %d (%s) model %s could not be attached to the chest", z, kSlotNames[z], s.mesh);
            return false;
        }
    } else {
        HandCarrySetWorldLocal(s.carry, s.rel);
    }
    PromptModelSetVisible(s.vis, false);   // the visibility apply below shows it
    s.shown = false;
    return true;
}

void ApplySlotVisibility(Slot& s)
{
    if (!s.vis.object || !s.carry.active) { return; }
    const bool want = s.want && !NearEyesCut(s.eyes, static_cast<char*>(s.vis.object) - 40, s.visMesh, "vest");
    if (s.shown != want && PromptModelSetVisible(s.vis, want)) { s.shown = want; }
}

// posed: a throwable readied for the throw (ArmThrow) - the LEFT copy sits in Jay's posed hold mirrored (ThrowPoseLeftLocal), the hand's
// fingers round it (boneblend's throwable finger pass), instead of on the holder (public test 2 W1: clips 151841_5, 154031_16 - the
// grenade on the wrist, the fingers open). A mesh with no row keeps the holder placement below.
void ShowHandOn(HandVis& v, int h, void* body, const char* mesh, bool posed, bool flipZ = false, bool lensOut = false)
{
    if (v.vis.object && !PromptModelAlive(v.vis)) { v.vis = {}; HandCarryForget(v.carry, "vest hand model gone"); }
    if (v.vis.object && strcmp(v.visMesh, mesh) != 0) {
        PromptModelSetVisible(v.vis, false);
        if (v.carry.active) { HandCarryReleaseWorld(v.carry, nullptr, "vest hand model changes item"); }
        v.vis = {};
    }
    if (!v.vis.object) { strncpy_s(v.visMesh, mesh, _TRUNCATE); }
    if ((!v.vis.object && !PromptModelCreate(reinterpret_cast<void*>(g_player), mesh, v.vis)) || !PromptModelSetMesh(v.vis, mesh)) {
        LOG("[VEST] %s hand model %s could not be created", h ? "LEFT" : "RIGHT", mesh);
        v.vis = {};
        return;
    }
    {
        // Test vest-24 (Jay: "the left hand mirroring provides an upside down model that doesnt line up with the actual hand, similar to
        // the original weapon left hand issue"): the LEFT holder is the engine's mirrored bone - the left copy takes the left akimbo
        // weapon's turn (left_weapon_rot_*, default roll 180 - the fix Jay confirmed on melee), about the holder.
        float local[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
        if (h == 1 && posed && ThrowPoseLeftLocal(mesh, local)) {
            // Jay's row, mirrored (logged once by boneblend's [THROWPOSE L])
        } else if (h == 1) {
            const float kD = 0.01745329f;
            const float px = LeftWeaponRot[0] * kD, yy = LeftWeaponRot[1] * kD, rz = LeftWeaponRot[2] * kD;
            const float cp = cosf(px), sp = sinf(px), cy = cosf(yy), sy = sinf(yy), cr = cosf(rz), sr = sinf(rz);
            const float Rx[9] = { 1, 0, 0, 0, cp, -sp, 0, sp, cp };
            const float Ry[9] = { cy, 0, sy, 0, 1, 0, -sy, 0, cy };
            const float Rz[9] = { cr, -sr, 0, sr, cr, 0, 0, 0, 1 };
            float t1[9], R[9];
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    t1[r * 3 + c] = Rx[r * 3] * Ry[c] + Rx[r * 3 + 1] * Ry[3 + c] + Rx[r * 3 + 2] * Ry[6 + c];
                }
            }
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    R[r * 3 + c] = t1[r * 3] * Rz[c] + t1[r * 3 + 1] * Rz[3 + c] + t1[r * 3 + 2] * Rz[6 + c];
                }
            }
            for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { local[r * 4 + c] = R[r * 3 + c]; } }
        }
        // WEAPONS UL1 (uv_lamp_wrap): the lamp in the game's baton grip row's item frame, its lens on the baton's handle line (uvwrap_logic.h) -
        // the row's own frame replaces the left turn, the fist tilt and the flip below. The fingers take the same row (lidhand LidHandPoseRow).
        float wrapRow[12];
        const bool wrap = lensOut && UvLampWrap && LidHandRowHold(uvwrap::kGripRow, h, wrapRow);
        if (wrap) {
            uvwrap::LampOnHolder(wrapRow, flipZ, local);
            static int s_wrapSaid = 0;
            if (!v.shown && ++s_wrapSaid <= 20) {
                LOG("[UVLAMP] WRAP HOLD %s hand: the lamp hangs in the %s grip at (%.3f %.3f %.3f) m from the holder, lens (%.2f %.2f %.2f) - "
                    "the fingers round the barrel", h ? "LEFT" : "RIGHT", uvwrap::kGripRow, local[3], local[7], local[11], local[2], local[6], local[10]);
            }
        }
        // UL4: the lamp in the fist, the lens between the thumb's side and the fingers (uvlamp_logic.h; UL3 pointed it out of the back of the hand)
        if (lensOut && !wrap) { uvlamp::InFist(local, h == 1, UvLampTilt); }
        if (flipZ && !wrap) {   // the UV lamp's lens at the mesh's -Z: 180 about the holder's Y
            for (int r = 0; r < 3; ++r) { local[r * 4] = -local[r * 4]; local[r * 4 + 2] = -local[r * 4 + 2]; }
        }
        void* copy = static_cast<char*>(v.vis.object) - 40;
        // Test 10 (Jay: grenades and dynamite "sitting too far back in the hand"; clips 124119_16, 124138_17, 124152_18: the LEFT copy one
        // hand length back, on the wrist, the fingers curled round nothing). The l_handholder element is the animation's, the fingers are the
        // hand bone's: the left copy hangs off l_hand, with the handholder where the mesh ASSET has it (the right item's rule: r_hand x rel).
        int elem = g_holder[h];
        float hold[12];
        if (h == 1 && g_handL >= 0 && HandHolderAuthored(1, hold)) {
            float onHand[12];
            Mul34(hold, local, onHand);
            // The posed row places the mesh's "Holder" element; the copy is moved by its root - the difference is taken out when there is one.
            float W[12], H[12], Wi[12], rh[12], rhi[12];
            const int hid = posed ? BowItemElemId(reinterpret_cast<uintptr_t>(copy), "Holder") : -1;
            float off = 0.0f;
            if (hid >= 0 && LidObjWorld(copy, W) && BowItemElemWorld(reinterpret_cast<uintptr_t>(copy), hid, H) && Inv34(W, Wi)) {
                Mul34(Wi, H, rh);
                off = std::sqrt(rh[3] * rh[3] + rh[7] * rh[7] + rh[11] * rh[11]);
                if (off < 0.40f && Inv34(rh, rhi)) { Mul34(onHand, rhi, local); } else { memcpy(local, onHand, sizeof(local)); }
            } else {
                memcpy(local, onHand, sizeof(local));
            }
            elem = g_handL;
            if (!v.shown) {
                static int s_said = 0;
                float B[12], G[12], Bi[12], g[12] = {};
                if (ElemW(body, g_handL, B) && ElemW(body, g_holder[1], G) && Inv34(B, Bi)) { Mul34(Bi, G, g); }
                if (++s_said <= 60) {
                    // [PROBE: LEFTHOLD] gate=none  site=HEADSET  log-only=no
                    LOG("[LEFTHOLD] %s%s hangs off the LEFT HAND bone at (%.3f %.3f %.3f) m | the game's handholder now (%.3f %.3f %.3f), the asset's "
                        "(%.3f %.3f %.3f) | the mesh's Holder is %.0f mm from its root", mesh, posed ? " (posed hold)" : "", local[3], local[7], local[11],
                        g[3], g[7], g[11], hold[3], hold[7], hold[11], off * 1000.0f);
                }
            }
        }
        if (v.carry.active && v.carry.onElem != elem) { HandCarryReleaseWorld(v.carry, nullptr, "vest hand model changes bone"); }
        if (!v.carry.active) {
            if (!HandCarryTakeWorld(v.carry, copy, body, elem, local)) {
                LOG("[VEST] %s hand model could not be attached to the hand", h ? "LEFT" : "RIGHT");
                return;
            }
        } else if (HandCarryRelChanged(v.carry, local)) {
            // public test 2 W1: the copy stays attached between draws (HideHand only hides it) - a posed throw after a plain draw of the
            // same mesh (or the other way round) moves it to the right hold. Only on a change.
            HandCarrySetWorldLocal(v.carry, local);
        }
    }
    v.shown = PromptModelSetVisible(v.vis, true);
}
void ShowHand(int h, void* body, const char* mesh, bool posed = false) { ShowHandOn(g_handVis[h], h, body, mesh, posed); }

void HideHand(int h)
{
    HandVis& v = g_handVis[h];
    if (v.shown && v.vis.object && PromptModelAlive(v.vis)) { PromptModelSetVisible(v.vis, false); }
    v.shown = false;
}

void Pulse(int h, float a, int ms) { PulseController(h ? kLeftHand : kRightHand, a, ms); }

float Squeeze(int h)
{
    float s = 0.0f;
    return GetControllerSqueeze(h ? kLeftHand : kRightHand, s) ? s : 1.0f;   // unknown = still held (never a false let-go)
}
float Trigger(int h)
{
    float t = 0.0f;
    return GetControllerTrigger(h ? kLeftHand : kRightHand, t) ? t : 0.0f;
}

// The mouth: 7.5 cm below and 7 cm in front of the eyes (OpenXR: +Y up, -Z forward).
float MouthDistance(int h)
{
    XrPosef head{}, grip{};
    if (!GetHeadPose(head) || !GetControllerGripPose(h ? kLeftHand : kRightHand, grip)) { return 99.0f; }
    const float qx = head.orientation.x, qy = head.orientation.y, qz = head.orientation.z, qw = head.orientation.w;
    const float v[3] = { 0.0f, -0.075f, -0.07f };
    // v' = v + 2w(q x v) + 2 q x (q x v)
    const float cx = qy * v[2] - qz * v[1], cy = qz * v[0] - qx * v[2], cz = qx * v[1] - qy * v[0];
    const float m[3] = { v[0] + 2.0f * (qw * cx + qy * cz - qz * cy), v[1] + 2.0f * (qw * cy + qz * cx - qx * cz),
                         v[2] + 2.0f * (qw * cz + qx * cy - qy * cx) };
    const float dx = grip.position.x - (head.position.x + m[0]);
    const float dy = grip.position.y - (head.position.y + m[1]);
    const float dz = grip.position.z - (head.position.z + m[2]);
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

void HandMesh(void* vis, int h, char* out, size_t n)
{
    out[0] = 0;
    uintptr_t model = 0;
    if (vis && Rd(reinterpret_cast<uintptr_t>(vis) + (h ? 0x1028 : 0x1020), model) && model) { ItemMeshName(model, out, n); }
}

void Learn(int id, const char* mesh, const char* how)
{
    if (id < 0 || !mesh || !mesh[0] || ContainsI(mesh, "fists") || ContainsI(mesh, "player")) { return; }
    const char* had = LearnedMesh(id);
    if (had && strcmp(had, mesh) == 0) { return; }
    int i = 0;
    while (i < g_nLearned && g_learned[i].id != id) { ++i; }
    if (i == g_nLearned) {
        if (g_nLearned >= 64) { return; }
        ++g_nLearned;
    }
    g_learned[i].id = id;
    strncpy_s(g_learned[i].mesh, mesh, _TRUNCATE);
    LOG("[VEST] item ID %d model learned (%s): %s", id, how, mesh);
    for (int z = 0; z < kSlots; ++z) {
        Slot& s = g_slots[z];
        if (s.id == id && strcmp(s.mesh, mesh) != 0) {
            strncpy_s(s.mesh, mesh, _TRUNCATE);
            if (s.vis.object && PromptModelAlive(s.vis)) { PromptModelSetMesh(s.vis, s.mesh); }
        }
    }
}

bool Assign(int z, int h, void* body, uintptr_t entry, int id, const char* meshHint, const char* how)
{
    if (z < 0 || z >= kSlots || g_slots[z].id >= 0) { return false; }
    if (SlotBlocked(z)) {
        LOG("[VEST] %s hand at the %s slot: a PISTOL is holstered there - REFUSED", h ? "LEFT" : "RIGHT", kSlotNames[z]);
        Pulse(h, 0.9f, 60);
        return false;
    }
    if (!entry || id < 0) {
        LOG("[VEST] %s hand at the %s slot: nothing to put there (%s - no item)", h ? "LEFT" : "RIGHT", kSlotNames[z], how);
        Pulse(h, 0.9f, 60);
        return false;
    }
    for (int k = 0; k < kSlots; ++k) {
        if (g_slots[k].id == id) {
            LOG("[VEST] %s hand at the %s slot: item ID %d is already on the %s slot", h ? "LEFT" : "RIGHT", kSlotNames[z], id,
                kSlotNames[k]);
            Pulse(h, 0.9f, 60);
            return false;
        }
    }
    Slot& s = g_slots[z];
    const int type = ItemTypeOf(entry);
    char cls[96];
    const char* learned = LearnedMesh(id);
    if (meshHint && meshHint[0]) { Learn(id, meshHint, "the carried world item"); learned = LearnedMesh(id); }
    const int kind = Classify(entry, type, learned ? learned : meshHint, cls, sizeof(cls));
    // Utilities and consumables only (Jay after test vest-11: sugar, a crafting valuable, landed on a slot). Test vest-11's types:
    // 2 = healing (first aid, food), the throwable mask = throwables (25 firecracker, 28 molotov, 40 stars), 5 = crafting parts,
    // 114 = sugar, 47 = the grappling hook. Boosters by name until their type is read. Anything else is REFUSED, named in the log.
    const char* nameForKind = learned ? learned : meshHint;
    const bool allowed = kind == kMedkit || kind == kThrowable || kind == kBooster || (kind == kFood && type == kMedkitType);
    if (!allowed) {
        LOG("[VEST] %s hand at the %s slot: item ID %d type %d (model %s, class %s) is not a utility / consumable / throwable - REFUSED",
            h ? "LEFT" : "RIGHT", kSlotNames[z], id, type, nameForKind ? nameForKind : "?", cls);
        Pulse(h, 0.9f, 60);
        return false;
    }
    // Test vest-19 (Jay: "preventing me from attaching it to the vest for immediate use"): a medkit goes on ANY slot; the waist pouch
    // still holds medkits only.
    if (z == 4 && kind != kMedkit) {
        LOG("[VEST] %s hand at the %s slot: item ID %d (%s) - the waist pouch holds medkits only", h ? "LEFT" : "RIGHT", kSlotNames[z], id,
            KindName(kind));
        Pulse(h, 0.9f, 60);
        return false;
    }
    if (z >= 5) { LOG("[BELT] %s takes item ID %d (%s)", z == 5 ? "LEFT" : "RIGHT", id, KindName(kind)); }
    s.id = id;
    s.type = type;
    s.kind = kind;
    strncpy_s(s.mesh, learned ? learned : (meshHint && meshHint[0] ? meshHint : DefaultMesh(kind)), _TRUNCATE);
    SlotRel(z, s.rel);
    s.relOk = g_bOk;
    s.want = true;
    InterlockedExchange(&g_slotIdV[z], id);
    RefreshInventory();
    const bool visOk = MakeSlotVisual(z, body);
    ApplySlotVisibility(s);
    LOG("[VEST] %s slot <- item ID %d (%s): type %d, class '%s', kind %s, count %d, model %s%s%s", kSlotNames[z], id, how, type, cls,
        KindName(kind), s.count, s.mesh, learned ? " (learned)" : "", visOk ? "" : " | *** model NOT shown ***");
    Pulse(h, 0.6f, 40);
    return true;
}

void EndHand(int h, const char* why)
{
    HandCtl& c = g_ctl[h];
    if (c.slot >= 0 && c.slot < kSlots) {
        Slot& s = g_slots[c.slot];
        if (s.id >= 0) {
            if (s.count <= 0 && g_invCount >= 0) {
                LOG("[VEST] %s slot: item ID %d ran out - slot cleared", kSlotNames[c.slot], s.id);
                ClearSlot(c.slot, "vest slot ran out");
            } else {
                s.want = true;
            }
        }
    }
    HideHand(h);
    if (c.state == kThrowing) {
        InterlockedExchangePointer(&g_throwEntryV, nullptr);
        InterlockedExchange(&g_throwHandV, 0);
        ThrowableSetHand(0);
    }
    LOG("[VEST] %s hand: %s", h ? "LEFT" : "RIGHT", why);
    c.state = kIdle;
    c.inertDrop = false;
    c.slot = -1;
    c.id = -1;
    c.kind = kNone;
    InterlockedExchange(&g_busyV[h], 0);
}

// A throwable readied in hand h for the throw (a vest draw, or a picked-up throwable - test vest-19). Jay after test 14: "See if there is
// a bug that requires an item to actually be equipped to the utility menu": the select writes the game's override when +BDD850 refuses an
// item that is not on the row; the line says which case it was.
bool ArmThrow(int h, uintptr_t entry, int id, const char* mesh, void* body, uintptr_t player, int countBefore, const char* from)
{
    HandCtl& c = g_ctl[h];
    const int onRow = InQuickRow(player, entry);
    NoteOurs(player, entry, false);
    if (!SelectEquip(player, entry)) {
        LOG("[VEST] %s hand: throwable item ID %d (%s): the game would not select it (selected now %p, on the quick row %d)", h ? "LEFT" : "RIGHT",
            id, from, reinterpret_cast<void*>(SelectedEquip(player)), onRow);
        Pulse(h, 0.9f, 60);
        return false;
    }
    LOG("[VEST] %s hand: throwable item ID %d (%s) selected for the throw - on the game's quick row: %s", h ? "LEFT" : "RIGHT", id, from,
        onRow > 0 ? "yes" : onRow == 0 ? "NO (selected by the vest's own write)" : "unreadable");
    InterlockedExchange(&g_throwHandV, h);
    ThrowableSetHand(h);
    if (h == 1 && mesh && mesh[0]) { ShowHand(h, body, mesh, true); }
    InterlockedExchangePointer(&g_throwEntryV, reinterpret_cast<void*>(entry));
    c.state = kThrowing;
    c.sawBusy = false;
    c.countBefore = countBefore;
    c.t0 = GetTickCount64();
    InterlockedExchange(&g_busyV[h], 1);
    Pulse(h, 0.6f, 40);
    return true;
}

void Draw(int h, int z, void* body, uintptr_t player)
{
    HandCtl& c = g_ctl[h];
    Slot& s = g_slots[z];
    RefreshInventory();
    if (s.count <= 0 || !s.entry) {
        LOG("[VEST] %s hand drew from the %s slot: item ID %d - none left (count %d) - slot cleared", h ? "LEFT" : "RIGHT", kSlotNames[z],
            s.id, s.count);
        ClearSlot(z, "vest slot empty at a draw");
        Pulse(h, 0.9f, 60);
        return;
    }
    if (s.kind == kThrowable) {
        // Test vest-16 (Jay: "We should be able to grab any and all chest mounted items to utilize with the left hand"): either hand.
        // The throwable layer follows the drawing hand (ThrowableSetHand: its grip is the trigger, its motion the throw, its position the
        // release point); the game still readies the item on its right-hand rig, so a LEFT draw shows the model in the left hand and the
        // game's right-hand copy is hidden (boneblend WantHide, VestLeftThrowActive).
        if (!ThrowableHandEnable || ThrowableBusy()) {
            LOG("[VEST] %s hand drew a throwable - REFUSED (%s)", h ? "LEFT" : "RIGHT",
                !ThrowableHandEnable ? "throwable_hand_enable is off" : "a throw is live");
            Pulse(h, 0.9f, 60);
            return;
        }
        if (!ArmThrow(h, s.entry, s.id, s.mesh, body, player, s.count, kSlotNames[z])) { return; }
    } else {
        ShowHand(h, body, s.mesh);
        c.state = kHolding;
        c.trigWas = Trigger(h) >= 0.6f;
        c.trigSince = 0;
        c.mouthSince = 0;
    }
    c.slot = z;
    c.id = s.id;
    c.kind = s.kind;
    c.t0 = GetTickCount64();
    s.want = false;
    InterlockedExchange(&g_busyV[h], 1);
    LOG("[VEST] %s hand DREW item ID %d (%s, count %d) from the %s slot", h ? "LEFT" : "RIGHT", s.id, KindName(s.kind), s.count,
        kSlotNames[z]);
    Pulse(h, 0.6f, 40);
}

void BeginConsume(int h, void* vis)
{
    HandCtl& c = g_ctl[h];
    c.state = kConsuming;
    c.t0 = GetTickCount64();
    c.countBefore = CountOf(c.id);
    HandMesh(vis, 0, c.meshBefore[0], sizeof(c.meshBefore[0]));
    HandMesh(vis, 1, c.meshBefore[1], sizeof(c.meshBefore[1]));
    HideHand(h);
    Pulse(h, 0.7f, 60);
}

bool Use(int h, uintptr_t player, void* vis, const char* how, uintptr_t entry)
{
    HandCtl& c = g_ctl[h];
    struct { int id; int kind; uintptr_t entry; } s{ c.id, c.kind, entry };
    if (ThrowableBusy() || ThrowableHoldsL2()) {
        LOG("[VEST] %s hand %s: a throw is live - not used", h ? "LEFT" : "RIGHT", how);
        return false;
    }
    NoteOurs(player, s.entry, true);
    if (!SelectEquip(player, s.entry)) {
        LOG("[VEST] %s hand %s item ID %d: the game would not select it (selected now %p) - not used", h ? "LEFT" : "RIGHT", how, s.id,
            reinterpret_cast<void*>(SelectedEquip(player)));
        Pulse(h, 0.9f, 60);
        return false;
    }
    InterlockedExchange64(&g_useUntil, static_cast<LONG64>(GetTickCount64() + 150));
    LOG("[VEST] %s hand %s: item ID %d (%s) selected, use-equipment (L2) sent", h ? "LEFT" : "RIGHT", how, s.id, KindName(s.kind));
    BeginConsume(h, vis);
    return true;
}

// The player's health (PlayerDI + 0x125C, cheats.cpp kHealthOff) - test vest-20: a left-hand heal that "did not actually begin" is
// logged with the health it was sent at (the game refuses a medkit at full health).
float HealthNow()
{
    float hp = -1.0f;
    __try { if (g_player) { hp = *reinterpret_cast<const float*>(g_player + 0x125C); } } __except (EXCEPTION_EXECUTE_HANDLER) { hp = -1.0f; }
    return hp;
}

void SendHeal(int h, ULONGLONG now, const char* how)
{
    const int tap = HolsterHipTapMs < 40 ? 40 : (HolsterHipTapMs > 250 ? 250 : HolsterHipTapMs);
    InterlockedExchange64(&g_healUntil, static_cast<LONG64>(now + tap));
    g_ctl[h].healRetried = false;
    g_ctl[h].healthBefore = HealthNow();
    LOG("[VEST] %s hand: %s - HEAL sent (D-pad down %d ms) | health %.1f", h ? "LEFT" : "RIGHT", how, tap, g_ctl[h].healthBefore);
}

// The hand holder's world matrix: where the drawn model is shown (and where a let-go item is dropped).
bool HandWorld(void* body, int h, float W[12])
{
    return BowItemElemWorld(reinterpret_cast<uintptr_t>(body), g_holder[h], W);
}

// HOLSTER EDIT: an empty slot shows a marker model (a bandage roll) so it can be seen and grabbed.
void ShowMarker(int z, void* body, bool want)
{
    Marker& m = g_marker[z];
    if (!want) {
        if (m.shown && m.vis.object && PromptModelAlive(m.vis)) { PromptModelSetVisible(m.vis, false); }
        m.shown = false;
        return;
    }
    if (m.vis.object && !PromptModelAlive(m.vis)) { m.vis = {}; HandCarryForget(m.carry, "vest marker gone"); }
    if (!m.vis.object && !PromptModelCreate(reinterpret_cast<void*>(g_player), "bandage_roll_b.msh", m.vis)) { return; }
    float rel[12];
    SlotRel(z, rel);
    if (!m.carry.active) {
        void* copy = static_cast<char*>(m.vis.object) - 40;
        if (!HandCarryTakeWorld(m.carry, copy, body, g_spine, rel)) { return; }
    } else {
        HandCarrySetWorldLocal(m.carry, rel);
    }
    if (!m.shown) { m.shown = PromptModelSetVisible(m.vis, true); }
}

void ResetVisuals(const char* why)
{
    for (Marker& m : g_marker) {
        if (m.carry.active) { HandCarryForget(m.carry, why); }
        m = Marker{};
    }
    for (Slot& s : g_slots) {
        if (s.carry.active) { HandCarryForget(s.carry, why); }
        s.vis = {};
        s.shown = false;
    }
    for (HandVis& v : g_handVis) {
        if (v.carry.active) { HandCarryForget(v.carry, why); }
        v = HandVis{};
    }
}

// ===== THE UV LAMP ON THE COLLARBONE (orders U0 / U1, Jay after public test 3; log tag [UVLAMP]) =====
// A torch model (flashlight_cin.msh, the game's own 14 cm hand torch - the UV lamp has no model) rides the chest bone at the LEFT
// collarbone. U2 (Jay after test 4): the TRIGGER there with an EMPTY hand (either hand; a hand with a weapon may not) takes it into
// that hand, makes the UV lamp (ID 453, Flashlight_Superlight) the selected quick item and, once the game has it selected, lights it
// (L2 255) while the trigger stays pulled. Let go of the trigger: the model flies back to the collarbone, L2 (and R2 for the right
// hand) is held off until it reads released (the light goes off; the hook does not fire), and SelectionBack puts the hook back. The
// lamp is never dropped and never leaves the inventory: the model is ours, the item is only selected. No UV lamp owned = no model.
// The LIGHT still comes from where the game puts it (the head) - the U0b probe below finds out whether it can be moved to the hand.
constexpr int kUvLampId = 453;
const char* const kUvLampMesh = "flashlight_cin.msh";
const float kUvLampDefault[3] = { -0.10f, 0.17f, 0.15f };   // right / up / forward of the chest bone: the left collarbone
constexpr ULONGLONG kUvFlyMs = 180;
struct UvLamp {
    PromptModel vis;           // the collarbone copy (on the chest bone)
    HandCarry carry;
    bool shown = false;
    NearEyes eyes;
    float rel[12] = {};
    bool relOk = false;
    HandVis hand[2];           // the in-hand copies (on the hand holders)
    int held = -1;             // the hand holding it
    int owned = -1;            // CountOf(453) at the last look (-1 unknown)
    ULONGLONG ownedAt = 0;
    ULONGLONG flyT0 = 0;       // flying back from flyFrom (chest-bone frame) to the slot
    float flyFrom[12] = {};
    ULONGLONG heldAt = 0;
    bool wasEdit = false;
};
UvLamp g_uv;
volatile LONG g_uvWantV[2] = { 0, 0 };       // pad: the grip holds the lamp (taken at the press edge)
volatile LONG g_uvHeldV = -1;                // game: the hand that holds it
volatile float  g_uvAimDeg = 0.0f;           // game: the held lamp's lens pitch (deg, up +)
volatile LONG64 g_uvAimMs = 0;               // ... when
volatile LONG g_uvOwnedV = 0;                // game: the player owns the UV lamp (a model is shown)
volatile float g_uvDistV[2] = { -1.0f, -1.0f };
volatile LONG g_uvDragV[2] = { -1, -1 };     // the holster editor drags the lamp slot
volatile LONG g_uvMuteL2V = 0;               // L2 held off from a let-go until the button is released
volatile LONG g_uvL2V = 0;                   // what the game got for L2 last (VestPadL2Final)
volatile LONG g_uvMuteR2V = 0;               // the same for R2 after a RIGHT-hand lamp
volatile LONG64 g_uvBackV = 0;                // game: when the lamp was let go, while it is still the quick item (0 = the hook is back)
volatile LONG g_uvLitOkV = 0;                // game: the UV lamp is the selected quick item while held - the trigger may light it

void UvLampOffNow(float o[3]) { for (int k = 0; k < 3; ++k) { o[k] = kUvLampDefault[k] + UvLampOff[k]; } }

void UvLampRelNow(float rel[12])
{
    float o[3];
    UvLampOffNow(o);
    const float f = UvLampFlip ? -1.0f : 1.0f;   // the lens at the mesh's -Z: turned 180 about up
    const float R[9] = { f, 0, 0, 0, 1, 0, 0, 0, f };
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { rel[r * 4 + c] = g_B[r * 3] * R[c] + g_B[r * 3 + 1] * R[3 + c] + g_B[r * 3 + 2] * R[6 + c]; }
        rel[r * 4 + 3] = g_B[r * 3] * o[0] + g_B[r * 3 + 1] * o[1] + g_B[r * 3 + 2] * o[2];
    }
}

void UvSlotVisible(bool want)
{
    if (!g_uv.vis.object || !g_uv.carry.active) { return; }
    const bool w = want && !NearEyesCut(g_uv.eyes, static_cast<char*>(g_uv.vis.object) - 40, kUvLampMesh, "uvlamp");
    if (g_uv.shown != w && PromptModelSetVisible(g_uv.vis, w)) { g_uv.shown = w; }
}

bool UvSlotModel(void* body, const float rel[12])
{
    if (g_uv.vis.object && !PromptModelAlive(g_uv.vis)) { g_uv.vis = {}; HandCarryForget(g_uv.carry, "uv lamp model gone"); g_uv.shown = false; }
    if (!g_uv.vis.object) {
        if (!PromptModelCreate(reinterpret_cast<void*>(g_player), kUvLampMesh, g_uv.vis) || !PromptModelSetMesh(g_uv.vis, kUvLampMesh)) {
            static int s_n = 0;
            if (s_n++ < 5) { LOG("[UVLAMP] the collarbone model %s could not be created", kUvLampMesh); }
            g_uv.vis = {};
            return false;
        }
        PromptModelSetVisible(g_uv.vis, false);
        g_uv.shown = false;
    }
    if (!g_uv.carry.active) {
        if (!HandCarryTakeWorld(g_uv.carry, static_cast<char*>(g_uv.vis.object) - 40, body, g_spine, rel)) {
            static int s_n = 0;
            if (s_n++ < 5) { LOG("[UVLAMP] the collarbone model could not be attached to the chest"); }
            return false;
        }
        LOG("[UVLAMP] the lamp model rides the chest at body offset %.3f %.3f %.3f", rel[3], rel[7], rel[11]);
    } else if (HandCarryRelChanged(g_uv.carry, rel)) {
        HandCarrySetWorldLocal(g_uv.carry, rel);
    }
    return true;
}

void UvHideHand(int h)
{
    HandVis& v = g_uv.hand[h];
    if (v.shown && v.vis.object && PromptModelAlive(v.vis)) { PromptModelSetVisible(v.vis, false); }
    v.shown = false;
}

void UvLetGo(void* body, ULONGLONG now, const char* why)
{
    const int h = g_uv.held;
    if (h < 0) { return; }
    float from[12];
    g_uv.flyT0 = body && RelFromHand(body, h, from) ? now : 0;
    if (g_uv.flyT0) { memcpy(g_uv.flyFrom, from, sizeof(from)); }
    UvHideHand(h);
    g_uv.held = -1;
    InterlockedExchange(&g_uvHeldV, -1);
    InterlockedExchange(&g_uvLitOkV, 0);
    InterlockedExchange(&g_uvMuteL2V, 1);
    InterlockedExchange64(&g_uvBackV, static_cast<LONG64>(now));
    LOG("[UVLAMP] LET GO by the %s hand (%s) after %llu ms: the lamp flies back to the collarbone, L2 held off until released, the quick "
        "item goes back", h ? "LEFT" : "RIGHT", why, static_cast<unsigned long long>(now - g_uv.heldAt));
}

// ---- U0b: the probe (uv_lamp_probe; log only, plus one 1-second move try when uv_lamp_move_try) ----
// While the UV lamp is the selected quick item and L2 rises (the lamp switched on): the engine objects within 2.5 m of the eyes are
// listed at the press and 300 ms later; the ones that APPEARED are the light's candidates (class names). The first candidate whose
// class names a light is followed for 2 s (where it is against the eyes and the hands), then put on the lamp hand's holder every tick
// for 1 s, reading back where the game left it before each move: "STAYS" = the light can be carried by the hand; "SNAPS BACK" = the
// game places it every frame.
constexpr int kProbeMax = 128;
struct UvProbe {
    bool l2Was = false;
    ULONGLONG onAt = 0;
    int phase = 0;                       // 0 idle, 1 waiting for the +300 ms scan, 2 following, 3 the move try, 4 done
    uintptr_t base[kProbeMax] = {};
    int nBase = 0;
    uintptr_t cand = 0;
    char candCls[96] = {};
    ULONGLONG lastLog = 0;
    int moves = 0, stayed = 0, snapped = 0;
    float lastSet[3] = {};
    float orig[12] = {};                 // where it was when the move try began (put back at the end)
    bool origOk = false;
    int runs = 0;
    void* candParent = nullptr;          // U2: the tree walk's light - its parent (raw IControlObject), checked before every touch
    bool walkedAll = false;              // the first walk logs every class it meets
};
UvProbe g_probe;

// U2 (test 4: the radius query never sees the game's light - 6 switch-ons, NONE): walk the engine's object TREE instead. Up from the
// body model to its root (each ancestor logged), then every descendant (depth 7, 600 nodes): a node whose class names a flashlight
// (FlashlightVis, gamedll ctor +7579C0 - an IModelObject) or a light is logged with its parent, the parent's mesh element and where it
// is against the eyes. The first one (a flashlight first) becomes the probe's light. Raw IControlObject pointers; obj = ctl - 24.
float Dist3(const float a[3], const float b[3]);
bool UvStillChild(void* parent, void* ctl)
{
    if (!parent || !ctl) { return false; }
    void* kids[256];
    const int n = HandCarryCtlChildren(parent, kids, 256);
    for (int i = 0; i < n; ++i) { if (kids[i] == ctl) { return true; } }
    return false;
}

void UvTreeWalk(void* body, const float eyes[3], const char* when)
{
    char cls[96];
    void* root = body;
    for (int up = 0; up < 8; ++up) {
        void* p = HandCarryCtlParent(root);
        if (!p) { break; }
        if (!RttiClassNameOf(reinterpret_cast<uintptr_t>(p), cls, sizeof(cls))) { strcpy_s(cls, "?"); }
        LOG("[UVLAMP] TREE (%s): ancestor %d of the body %p is %p class %s", when, up + 1, body, p, cls);
        root = p;
    }
    constexpr int kMaxNodes = 600;
    static void* q[kMaxNodes];
    static void* par[kMaxNodes];
    static unsigned char dep[kMaxNodes];
    int head = 0, tail = 0, lights = 0;
    q[tail] = root; par[tail] = nullptr; dep[tail++] = 0;
    char seenCls[48][48] = {};
    int seenN[48] = {}, nSeen = 0;
    void* best = nullptr; void* bestPar = nullptr; bool bestFlash = false; char bestCls[96] = {};
    while (head < tail) {
        void* c = q[head]; void* pc = par[head]; const int d = dep[head]; ++head;
        if (!RttiClassNameOf(reinterpret_cast<uintptr_t>(c), cls, sizeof(cls))) { strcpy_s(cls, "?"); }
        if (!g_probe.walkedAll) {
            int k = 0;
            while (k < nSeen && strcmp(seenCls[k], cls) != 0) { ++k; }
            if (k < nSeen) { ++seenN[k]; } else if (nSeen < 48) { strncpy_s(seenCls[nSeen], cls, _TRUNCATE); seenN[nSeen++] = 1; }
        }
        const bool flash = ContainsI(cls, "flash");
        if (flash || ContainsI(cls, "light") || ContainsI(cls, "lamp")) {
            float W[12] = {};
            void* obj = static_cast<char*>(c) - 24;
            const bool wOk = HandCarryObjWorld(obj, W);
            const float wp[3] = { W[3], W[7], W[11] };
            int elem = -2;
            HandCarryParentElemOf(obj, &elem);
            char pcls[96] = "-";
            if (pc && !RttiClassNameOf(reinterpret_cast<uintptr_t>(pc), pcls, sizeof(pcls))) { strcpy_s(pcls, "?"); }
            if (lights++ < 24) {
                LOG("[UVLAMP] TREE (%s): %p class %s, depth %d, parent %p class %s on its mesh element %d, at %.2f %.2f %.2f (%.2f m from "
                    "the eyes) axes X %.2f %.2f %.2f Y %.2f %.2f %.2f Z %.2f %.2f %.2f", when, c, cls, d, pc, pcls, elem, wp[0], wp[1], wp[2],
                    wOk ? static_cast<double>(Dist3(wp, eyes)) : -1.0, W[0], W[4], W[8], W[1], W[5], W[9], W[2], W[6], W[10]);
            }
            if (wOk && pc && (!best || (flash && !bestFlash))) { best = c; bestPar = pc; bestFlash = flash; strncpy_s(bestCls, cls, _TRUNCATE); }
        }
        if (d >= 7) { continue; }
        void* kids[128];
        const int n = HandCarryCtlChildren(c, kids, 128);
        for (int i = 0; i < n && tail < kMaxNodes; ++i) { q[tail] = kids[i]; par[tail] = c; dep[tail++] = static_cast<unsigned char>(d + 1); }
    }
    if (!g_probe.walkedAll) {
        g_probe.walkedAll = true;
        char line[1400] = {};
        size_t at = 0;
        for (int k = 0; k < nSeen && at < sizeof(line) - 64; ++k) {
            const int w = _snprintf_s(line + at, sizeof(line) - at, _TRUNCATE, "%s%s x%d", k ? ", " : "", seenCls[k], seenN[k]);
            if (w > 0) { at += static_cast<size_t>(w); }
        }
        LOG("[UVLAMP] TREE (%s): %d nodes under the root %p - classes: %s", when, tail, root, line);
    }
    LOG("[UVLAMP] TREE (%s): %d nodes, %d light-like; the light to follow: %s", when, tail, lights, best ? bestCls : "NONE");
    if (best && !g_probe.cand) {
        g_probe.cand = reinterpret_cast<uintptr_t>(best) - 24;
        g_probe.candParent = bestPar;
        strncpy_s(g_probe.candCls, bestCls, _TRUNCATE);
    }
}

int UvScan(const float c[3], uintptr_t* out, int max) { return BodyGrabObjectsNear(c, 2.5f, out, max); }

float Dist3(const float a[3], const float b[3])
{
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}

void UvProbeTick(uintptr_t player, void* body, ULONGLONG now)
{
    if (!UvLampProbe || !body || g_refcam < 0) { g_probe.phase = 0; return; }
    const uintptr_t sel = SelectedEquip(player);
    const bool uvSel = sel && ItemIdOf(sel) == kUvLampId;
    const bool l2 = InterlockedCompareExchange(&g_uvL2V, 0, 0) >= 100;
    float E[12];
    if (!ElemW(body, g_refcam, E)) { return; }
    const float eyes[3] = { E[3], E[7], E[11] };
    const int lampHand = g_uv.held >= 0 ? g_uv.held : 1;
    float Hh[12];
    const bool handOk = ElemW(body, g_holder[lampHand], Hh);
    const float hand[3] = { Hh[3], Hh[7], Hh[11] };
    if (uvSel && l2 && !g_probe.l2Was && g_probe.phase == 0 && g_probe.runs < 6) {
        g_probe.runs++;
        g_probe.nBase = UvScan(eyes, g_probe.base, kProbeMax);
        g_probe.onAt = now;
        g_probe.phase = 1;
        g_probe.cand = 0;
        g_probe.candParent = nullptr;
        g_probe.moves = g_probe.stayed = g_probe.snapped = 0;
        LOG("[UVLAMP] PROBE %d: the UV lamp switched ON (L2) - %d engine objects within 2.5 m of the eyes now; the eyes at %.2f %.2f %.2f, "
            "look axes X %.2f %.2f %.2f  Y %.2f %.2f %.2f  Z %.2f %.2f %.2f", g_probe.runs, g_probe.nBase, eyes[0], eyes[1], eyes[2],
            E[0], E[4], E[8], E[1], E[5], E[9], E[2], E[6], E[10]);
    }
    if (g_probe.l2Was && !l2 && g_probe.phase > 0) {
        LOG("[UVLAMP] PROBE %d: the UV lamp switched OFF after %llu ms (phase %d%s)", g_probe.runs,
            static_cast<unsigned long long>(now - g_probe.onAt), g_probe.phase, g_probe.cand ? "" : ", no light found");
        // (MAIN review: no put-back write here - at the switch-off the game may already have freed the light; nothing else is written to it)
        if (g_probe.phase == 3 && g_probe.moves) {
            LOG("[UVLAMP] PROBE %d MOVE TRY cut short: %d moves, the light STAYED at the hand %d times, SNAPPED BACK %d", g_probe.runs,
                g_probe.moves, g_probe.stayed, g_probe.snapped);
        }
        g_probe.phase = 0;
    }
    g_probe.l2Was = l2;
    if (g_probe.phase == 1 && now - g_probe.onAt >= 300) {
        uintptr_t cur[kProbeMax];
        const int n = UvScan(eyes, cur, kProbeMax);
        int fresh = 0;
        for (int i = 0; i < n; ++i) {
            bool seen = false;
            for (int k = 0; k < g_probe.nBase && !seen; ++k) { seen = g_probe.base[k] == cur[i]; }
            char cls[96] = {};
            if (!RttiClassNameOf(cur[i], cls, sizeof(cls))) { strcpy_s(cls, "?"); }
            float W[12] = {};
            const bool wOk = HandCarryObjWorld(reinterpret_cast<void*>(cur[i]), W);
            const float wp[3] = { W[3], W[7], W[11] };
            const bool lightish = ContainsI(cls, "light") || ContainsI(cls, "flash") || ContainsI(cls, "lamp");
            if (!seen || lightish) {
                if (!seen) { ++fresh; }
                if (g_probe.runs == 1 || !seen) {
                    LOG("[UVLAMP] PROBE %d object %p class %s%s at %s%.2f %.2f %.2f (%.2f m from the eyes)", g_probe.runs,
                        reinterpret_cast<void*>(cur[i]), cls, seen ? " (was there before the switch-on)" : " - NEW SINCE THE SWITCH-ON",
                        wOk ? "" : "? ", W[3], W[7], W[11], wOk ? static_cast<double>(Dist3(wp, eyes)) : -1.0);
                }
            }
            if (!g_probe.cand && !seen && wOk && ContainsI(cls, "light")) {   // only a light that APPEARED (never a world lamp)
                g_probe.cand = cur[i];
                strncpy_s(g_probe.candCls, cls, _TRUNCATE);
            }
        }
        if (!g_probe.cand) { UvTreeWalk(body, eyes, "switched on"); }
        LOG("[UVLAMP] PROBE %d at +300 ms: %d objects, %d new; the light to follow: %s", g_probe.runs, n, fresh,
            g_probe.cand ? g_probe.candCls : "NONE (no object whose class names a light within 2.5 m - the light is not a level object here)");
        g_probe.phase = g_probe.cand ? 2 : 4;
        g_probe.lastLog = now;
    }
    if ((g_probe.phase == 2 || g_probe.phase == 3) && g_probe.candParent &&
        !UvStillChild(g_probe.candParent, reinterpret_cast<char*>(g_probe.cand) + 24)) {
        LOG("[UVLAMP] PROBE %d: the light %s left its parent (freed or moved) - stopped, not touched again", g_probe.runs, g_probe.candCls);
        g_probe.phase = 4;
        return;
    }
    if (g_probe.phase == 2 || g_probe.phase == 3) {
        float W[12];
        if (!HandCarryObjWorld(reinterpret_cast<void*>(g_probe.cand), W)) {
            LOG("[UVLAMP] PROBE %d: the light %p can no longer be read - stopped", g_probe.runs, reinterpret_cast<void*>(g_probe.cand));
            g_probe.phase = 4;
            return;
        }
        const float at[3] = { W[3], W[7], W[11] };
        if (g_probe.phase == 2) {
            if (now - g_probe.lastLog >= 250) {
                g_probe.lastLog = now;
                LOG("[UVLAMP] PROBE %d FOLLOW %s: at %.2f %.2f %.2f, %.3f m from the eyes, %.3f m from the %s hand | its axes X %.2f %.2f %.2f "
                    "Y %.2f %.2f %.2f Z %.2f %.2f %.2f", g_probe.runs, g_probe.candCls, at[0], at[1], at[2], Dist3(at, eyes),
                    handOk ? Dist3(at, hand) : -1.0f, lampHand ? "LEFT" : "RIGHT", W[0], W[4], W[8], W[1], W[5], W[9], W[2], W[6], W[10]);
            }
            if (now - g_probe.onAt >= 2300) {
                g_probe.phase = UvLampMoveTry && handOk ? 3 : 4;
                g_probe.onAt = now;
                memcpy(g_probe.orig, W, sizeof(W));
                g_probe.origOk = true;
                if (g_probe.phase == 4) { LOG("[UVLAMP] PROBE %d: follow done, no move try (uv_lamp_move_try off or no hand)", g_probe.runs); }
            }
        } else {
            if (g_probe.moves) {   // where the game left it since our last move
                const bool stays = Dist3(at, g_probe.lastSet) <= 0.03f;
                (stays ? g_probe.stayed : g_probe.snapped)++;
                if (g_probe.moves <= 3 || now - g_probe.lastLog >= 250) {
                    g_probe.lastLog = now;
                    LOG("[UVLAMP] PROBE %d MOVE %d: read back %.3f m from where we put it, %.3f m from the eyes -> %s", g_probe.runs,
                        g_probe.moves, Dist3(at, g_probe.lastSet), Dist3(at, eyes), stays ? "STAYS" : "SNAPPED BACK");
                }
            }
            if (now - g_probe.onAt >= 1000 || !handOk) {
                LOG("[UVLAMP] PROBE %d MOVE TRY DONE: %d moves; the light STAYED at the hand %d times, SNAPPED BACK %d -> %s", g_probe.runs,
                    g_probe.moves, g_probe.stayed, g_probe.snapped,
                    g_probe.stayed > g_probe.snapped * 4 ? "THE LIGHT CAN BE CARRIED BY THE HAND"
                    : g_probe.snapped > g_probe.stayed * 4 ? "the game places the light every frame (an attach would be overwritten)" : "mixed");
                if (g_probe.origOk) { HandCarryObjSetWorld(reinterpret_cast<void*>(g_probe.cand), g_probe.orig); }   // put back
                g_probe.phase = 4;
                return;
            }
            float M[12];
            memcpy(M, W, sizeof(M));   // its own turn kept; only its place moves to the hand
            M[3] = hand[0]; M[7] = hand[1]; M[11] = hand[2];
            if (HandCarryObjSetWorld(reinterpret_cast<void*>(g_probe.cand), M)) {
                g_probe.moves++;
                g_probe.lastSet[0] = M[3]; g_probe.lastSet[1] = M[7]; g_probe.lastSet[2] = M[11];
            }
        }
    }
}

// ---- UL3: the beam itself ----
// Read from the game (gamedll, Steam rvas): +D1EDB0(lamp, pos, dir, back, from, way) is the one place that says where the player's light is and where it
// shines; +D1E21F calls it each update and gives pos / dir to the light, the shaft and the flare (+10B4F70: SetWorldDir, SetWorldPosition); back / way are
// the cone that burns (+D1CCD3). The game's answer is the look and the head. While the lamp is in a hand ours is the drawn lamp's lens: up, down, left and
// right. Until test 14 only the look's pitch was bent to the hand; left and right stayed the head's.
using BeamFn = uintptr_t(__fastcall*)(void* lamp, float* pos, float* dir, float* back, float* from, float* way);
constexpr uintptr_t kBeamRva = 0xD1EDB0;
const unsigned char kBeamBytes[15] = { 0x48, 0x8B, 0xC4, 0x55, 0x53, 0x56, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0x68, 0xC8, 0x48 };
BeamFn g_beamTrue = nullptr;
volatile LONG g_beamLive = 0;
SRWLOCK g_beamLock = SRWLOCK_INIT;
uvlamp::Beam g_beam = {};            // under the lock
ULONGLONG g_beamAt = 0;              // ... when; 0 = none

void BeamSet(const uvlamp::Beam* b, ULONGLONG now)
{
    AcquireSRWLockExclusive(&g_beamLock);
    if (b) { g_beam = *b; }
    g_beamAt = b ? now : 0;
    ReleaseSRWLockExclusive(&g_beamLock);
}

uintptr_t __fastcall BeamHook(void* lamp, float* pos, float* dir, float* back, float* from, float* way)
{
    const uintptr_t r = g_beamTrue(lamp, pos, dir, back, from, way);
    uvlamp::Beam b;
    AcquireSRWLockShared(&g_beamLock);
    b = g_beam;
    const ULONGLONG at = g_beamAt;
    ReleaseSRWLockShared(&g_beamLock);
    if (!at || GetTickCount64() - at > uvlamp::kPoseMs || !pos || !dir || !back || !from || !way || !uvlamp::Near(pos, b.pos)) { return r; }
    static ULONGLONG s_said = 0;
    static unsigned s_lines = 0;
    const ULONGLONG now = GetTickCount64();
    if (now - s_said >= 1000 && s_lines < 120) {
        s_said = now;
        ++s_lines;
        const auto yaw = [](const float* d) { return atan2f(d[0], d[2]) * 57.29578f; };
        const auto up = [](const float* d) { return asinf(d[1] < -1.0f ? -1.0f : d[1] > 1.0f ? 1.0f : d[1]) * 57.29578f; };
        float turn = yaw(b.dir) - yaw(dir);
        turn += turn > 180.0f ? -360.0f : turn < -180.0f ? 360.0f : 0.0f;
        // [PROBE: UVLAMP] gate=uv_lamp_beam_hand  site=HEADSET  log-only=no (it writes the beam)
        LOG("[UVLAMP] BEAM OUT OF THE LAMP: the lens %+.0f deg up, the game's own beam %+.0f deg up; turned %.0f deg aside from it; %.2f m from the game's light", up(b.dir), up(dir), turn,
            Dist3(pos, b.pos));
    }
    memcpy(pos, b.pos, 12); memcpy(dir, b.dir, 12); memcpy(back, b.back, 12); memcpy(from, b.from, 12); memcpy(way, b.way, 12);
    return r;
}

void BeamInstall()
{
    static bool s_tried = false;
    if (s_tried) { return; }
    s_tried = true;
    const uintptr_t gd = reinterpret_cast<uintptr_t>(GetModuleHandleA("gamedll_x64_rwdi.dll"));
    int tries = 0;
    const bool ok = gd && InstallSingleGameDetour(gd + kBeamRva, kBeamBytes, 14, reinterpret_cast<void*>(&BeamHook), reinterpret_cast<void**>(&g_beamTrue), "lamp beam (UL3)", &tries);
    InterlockedExchange(&g_beamLive, ok ? 1 : 0);
    LOG("[UVLAMP] the beam hook (+D1EDB0) %s", ok ? "LIVE: the light comes out of the lamp in your hand" : "REFUSED: only the beam's tilt follows the hand, as before");
}

void UvLampTick(uintptr_t player, void* body, bool frameOk, ULONGLONG now)
{
    BeamInstall();
    if (g_uv.held < 0) { BeamSet(nullptr, now); }
    // UL1c: every install saved the old default (on) into its file, and a saved value beats the compiled one. Off once per session here; switched on
    // after that it runs. (The proper place is the settings' own migration - MAIN's file.)
    static bool s_probeOff = false;
    if (!s_probeOff) {
        s_probeOff = true;
        if (UvLampProbe || UvLampMoveTry) { LOG("[UVLAMP] PROBE OFF: the saved settings had the light probe on (the old default) - off for this session"); }
        UvLampProbe = UvLampMoveTry = false;
    }
    if (UvLampProbe) { UvProbeTick(player, body, now); }
    if (!UvLampEnable || !frameOk) {
        if (g_uv.held >= 0) { UvLetGo(body, now, "uv_lamp_enable off"); }
        UvSlotVisible(false);
        InterlockedExchange(&g_uvOwnedV, 0);
        return;
    }
    // owned? (the inventory list is read at most every 2 s for this)
    if (g_uv.owned < 0 || now - g_uv.ownedAt >= 2000) {
        if (now - g_invAt >= 1500) { RefreshInventory(); }
        const int was = g_uv.owned;
        g_uv.owned = CountOf(kUvLampId);
        g_uv.ownedAt = now;
        if ((was > 0) != (g_uv.owned > 0)) {
            LOG("[UVLAMP] the player %s the UV lamp (item ID %d, count %d)%s", g_uv.owned > 0 ? "HAS" : "does not have", kUvLampId,
                g_uv.owned, g_uv.owned > 0 ? " - the collarbone lamp is shown" : " - no collarbone lamp");
        }
        InterlockedExchange(&g_uvOwnedV, g_uv.owned > 0 ? 1 : 0);
    }
    // the hands' distances to the lamp slot
    float o[3];
    UvLampOffNow(o);
    for (int h = 0; h < 2; ++h) {
        float l[3];
        g_uvDistV[h] = HandLocal(body, h, l) ? std::sqrt((l[0] - o[0]) * (l[0] - o[0]) + (l[1] - o[1]) * (l[1] - o[1]) + (l[2] - o[2]) * (l[2] - o[2])) : -1.0f;
    }
    // the holster editor: grab the lamp and drag it (the model is shown while editing, owned or not)
    if (HolsterEditMode) {
        static bool down[2] = {};
        static float offAt[2][3], handAt[2][3];
        for (int h = 0; h < 2; ++h) {
            const bool was = down[h];
            const float sq = Squeeze(h);
            down[h] = was ? sq >= 0.35f : sq >= 0.5f;
            float l[3];
            if (!HandLocal(body, h, l)) { continue; }
            const int dragging = static_cast<int>(InterlockedCompareExchange(&g_uvDragV[h], 0, 0));
            if (dragging < 0 && down[h] && !was && g_uvDistV[h] >= 0.0f && g_uvDistV[h] <= UvLampReach * 1.4f &&
                (g_nearDistV[h] < 0.0f || g_uvDistV[h] < g_nearDistV[h]) && InterlockedCompareExchange(&g_wDragV[h], 0, 0) < 0) {
                UvLampOffNow(offAt[h]);
                for (int k = 0; k < 3; ++k) { handAt[h][k] = l[k]; }
                InterlockedExchange(&g_uvDragV[h], 1);
                Pulse(h, 0.7f, 40);
                LOG("[UVLAMP] HOLSTER EDIT: %s hand GRABBED the lamp slot", h ? "LEFT" : "RIGHT");
            } else if (dragging >= 0) {
                for (int k = 0; k < 3; ++k) { UvLampOff[k] = offAt[h][k] + l[k] - handAt[h][k] - kUvLampDefault[k]; }
                if (!down[h]) {
                    InterlockedExchange(&g_uvDragV[h], -1);
                    Pulse(h, 0.6f, 40);
                    float n[3];
                    UvLampOffNow(n);
                    LOG("[UVLAMP] HOLSTER EDIT: %s hand SET the lamp slot at body offset %.3f %.3f %.3f", h ? "LEFT" : "RIGHT", n[0], n[1], n[2]);
                }
            }
        }
        g_uv.wasEdit = true;
    } else if (g_uv.wasEdit) {
        for (int h = 0; h < 2; ++h) { InterlockedExchange(&g_uvDragV[h], -1); }
        g_uv.wasEdit = false;
    }
    if (g_uv.held < 0 && InterlockedCompareExchange64(&g_uvBackV, 0, 0)) {
        const uintptr_t cur = SelectedEquip(player);
        if (!cur || ItemIdOf(cur) != kUvLampId) { InterlockedExchange64(&g_uvBackV, 0); }   // the hook (or what the player chose) is back
    }
    float rel[12];
    UvLampRelNow(rel);
    // take / hold / let go
    if (g_uv.held < 0 && !HolsterEditMode && g_uv.owned > 0) {
        for (int h = 0; h < 2 && g_uv.held < 0; ++h) {
            if (!InterlockedCompareExchange(&g_uvWantV[h], 0, 0)) { continue; }
            RefreshInventory();
            const uintptr_t entry = EntryOf(kUvLampId);
            if (!entry) {
                LOG("[UVLAMP] TAKE by the %s hand refused: no UV lamp in the inventory list", h ? "LEFT" : "RIGHT");
                InterlockedExchange(&g_uvWantV[h], 0);
                continue;
            }
            const uintptr_t cur = SelectedEquip(player);
            NoteOurs(player, entry, false);
            const bool sel = cur == entry || SelectEquip(player, entry);
            g_uv.held = h;
            g_uv.heldAt = now;
            g_uv.flyT0 = 0;
            InterlockedExchange(&g_uvHeldV, h);
            InterlockedExchange(&g_uvMuteL2V, 0);
            InterlockedExchange64(&g_uvBackV, 0);
            if (UvLampInHand) { ShowHandOn(g_uv.hand[h], h, body, kUvLampMesh, false, UvLampFlip, true); }
            Pulse(h, 0.4f, 25);
            LOG("[UVLAMP] TAKEN by the %s hand (%.3f m from the slot): the UV lamp (entry %p) is the quick item - %s (it was ID %d); the "
                "grapple's button lights it", h ? "LEFT" : "RIGHT", static_cast<double>(g_uvDistV[h]), reinterpret_cast<void*>(entry),
                sel ? "selected" : "*** SELECT FAILED ***", cur ? ItemIdOf(cur) : -1);
        }
    }
    if (g_uv.held >= 0) {
        const int h = g_uv.held;
        {
            const uintptr_t cur = SelectedEquip(player);
            const LONG ok = cur && ItemIdOf(cur) == kUvLampId ? 1 : 0;
            if (InterlockedExchange(&g_uvLitOkV, ok) != ok) {
                LOG("[UVLAMP] %s (%llu ms after the take)%s", ok ? "the UV lamp is the quick item - the trigger lights it"
                    : "the quick item is no longer the UV lamp - the trigger does not light anything", static_cast<unsigned long long>(now - g_uv.heldAt),
                    UvLampInHand ? " | IN THE HAND: lens out of the fist" : " | HEADLAMP STYLE: it stays on the collarbone, the beam follows the head");
            }
        }
        if (!InterlockedCompareExchange(&g_uvWantV[h], 0, 0)) {
            UvLetGo(body, now, "the trigger was let go");
        } else if (!FistSwapHandEmpty(player, h)) {
            InterlockedExchange(&g_uvWantV[h], 0);
            UvLetGo(body, now, "a weapon came into that hand");
        } else if (UvLampInHand && !g_uv.hand[h].shown) {
            ShowHandOn(g_uv.hand[h], h, body, kUvLampMesh, false, UvLampFlip, true);
        }
        // the beam's pitch from the drawn lamp's own lens axis (test 8: the controller's -Z read +31..+55 deg with the lamp held level)
        float m[12];
        if (UvLampInHand && g_uv.hand[h].shown && g_uv.hand[h].vis.object && LidObjWorld(static_cast<char*>(g_uv.hand[h].vis.object) - 40, m)) {
            const float s = UvLampFlip ? -1.0f : 1.0f;
            const float zx = m[2] * s, zy = m[6] * s, zz = m[10] * s, l = sqrtf(zx * zx + zy * zy + zz * zz);
            if (l > 0.5f) {
                const float fy = zy / l;
                g_uvAimDeg = asinf(fy < -1.0f ? -1.0f : fy > 1.0f ? 1.0f : fy) * 57.29578f;
                InterlockedExchange64(&g_uvAimMs, static_cast<LONG64>(now));
            }
            static ULONGLONG s_heldAt = 0;
            static unsigned s_heldLines = 0;
            float D[12], gp[3], gc[9];
            if (g_uv.held >= 0 && now - s_heldAt >= 1000 && s_heldLines < 200 && RigDrawnHolderRead(h, D) && RigGripWorldRead(h, gp, gc, nullptr)) {
                s_heldAt = now;
                ++s_heldLines;
                const float lens[3] = { zx, zy, zz }, fingers[3] = { D[0], D[4], D[8] };
                float point[3];   // the controller's pointing line: 42.8 degrees below its handle's (this runtime's aim pose, [FIREORIGIN])
                for (int r = 0; r < 3; ++r) { point[r] = -0.6794f * gc[r * 3 + 1] - 0.7337f * gc[r * 3 + 2]; }
                // [PROBE: UVLAMP] gate=uv_lamp_in_hand  site=HEADSET  log-only=yes
                LOG("[UVLAMP] IN THE FIST %s hand: the lens %.0f deg off the fingers, %.0f deg off where the controller points (tilt %.0f)", h ? "LEFT" : "RIGHT",
                    uvlamp::AngleDeg(lens, fingers), uvlamp::AngleDeg(lens, point), UvLampWrap ? 25.0f : UvLampTilt);
            }
            uvlamp::Beam b;
            if (UvLampBeamHand && g_uv.held >= 0 && InterlockedCompareExchange(&g_uvLitOkV, 0, 0) && uvlamp::FromLamp(m, UvLampFlip, &b)) { BeamSet(&b, now); } else { BeamSet(nullptr, now); }
        }
    }
    // the collarbone copy: hidden while held; flies back from the hand after a let-go
    const bool showSlot = (g_uv.owned > 0 || HolsterEditMode) && (g_uv.held < 0 || !UvLampInHand);   // headlamp style: it stays on the collarbone
    if (showSlot) {
        float r[12];
        memcpy(r, rel, sizeof(r));
        if (g_uv.flyT0) {
            const float t = static_cast<float>(now - g_uv.flyT0) / static_cast<float>(kUvFlyMs);
            if (t >= 1.0f) {
                g_uv.flyT0 = 0;
            } else {
                const float e = t * t * (3.0f - 2.0f * t);
                for (int k = 0; k < 12; ++k) { r[k] = g_uv.flyFrom[k] + (rel[k] - g_uv.flyFrom[k]) * e; }   // rows re-made below
                // keep the turn orthonormal: X and Z re-normalised, Y = Z x X
                float X[3] = { r[0], r[4], r[8] }, Z[3] = { r[2], r[6], r[10] };
                Norm3(X);
                const float d = X[0] * Z[0] + X[1] * Z[1] + X[2] * Z[2];
                for (int k = 0; k < 3; ++k) { Z[k] -= d * X[k]; }
                Norm3(Z);
                const float Y[3] = { Z[1] * X[2] - Z[2] * X[1], Z[2] * X[0] - Z[0] * X[2], Z[0] * X[1] - Z[1] * X[0] };
                for (int k = 0; k < 3; ++k) { r[k * 4] = X[k]; r[k * 4 + 1] = Y[k]; r[k * 4 + 2] = Z[k]; }
            }
        }
        if (UvSlotModel(body, r)) { UvSlotVisible(true); }
    } else {
        UvSlotVisible(false);
    }
}

}  // namespace

bool VestHandBusy(int hand) { return InterlockedCompareExchange(&g_busyV[hand ? 1 : 0], 0, 0) != 0; }

int VestZoneOf(int hand)
{
    if (!VestEnable) { return -1; }
    const int h = hand ? 1 : 0;
    if (GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_zoneMs[h], 0, 0)) > 250) { return -1; }
    return static_cast<int>(InterlockedCompareExchange(&g_zoneV[h], 0, 0));
}

int VestZoneDebug(int hand, float local[3], float* nearest)
{
    const int hh = hand ? 1 : 0;
    for (int k = 0; k < 3; ++k) { local[k] = g_handLocalV[hh][k]; }
    *nearest = g_nearDistV[hh];
    return static_cast<int>(InterlockedCompareExchange(&g_nearV[hh], 0, 0));
}

bool VestPistolSpotFree(int weaponSlot)
{
    int a = -1, b = -1;
    if (!weaponholster::VestSlotsOf(weaponSlot, &a, &b)) { return true; }
    if (!VestEnable) { return true; }
    return InterlockedCompareExchange(&g_slotIdV[a], 0, 0) < 0 && (b < 0 || InterlockedCompareExchange(&g_slotIdV[b], 0, 0) < 0);
}

int VestFreeZoneOf(int hand)
{
    const int z = VestZoneOf(hand);
    return z >= 0 && InterlockedCompareExchange(&g_slotIdV[z], 0, 0) < 0 ? z : -1;
}

void VestOnStowed(int hand, int zone, int id, const char* mesh)
{
    if (!VestEnable || zone < 0 || zone >= kSlots) { return; }
    g_stow.pending = true;
    g_stow.hand = hand ? 1 : 0;
    g_stow.zone = zone;
    g_stow.id = id;
    strncpy_s(g_stow.mesh, mesh ? mesh : "", _TRUNCATE);
}

void VestOnCarriedTaken(int hand, uintptr_t entry)
{
    const int h = hand ? 1 : 0;
    g_taken[h].pending = true;
    g_taken[h].entry = entry;
}

bool VestPadOwns(int hand, bool blocked)
{
    static bool down[2] = {}, owned[2] = {};
    const int h = hand ? 1 : 0;
    if (HolsterEditMode && (VestEnable || WeaponHolsterExperimental)) {
        // the body editors (game tick) drag a vest or weapon slot: a press near one is theirs - no L1 / R1, nothing else
        const bool was = down[h];
        float sq = 0.0f;
        if (GetControllerSqueeze(h ? kLeftHand : kRightHand, sq)) { down[h] = was ? sq >= 0.35f : sq >= 0.5f; }
        if (down[h] && !was) {
            const int n = static_cast<int>(InterlockedCompareExchange(&g_nearV[h], 0, 0));
            const bool vestNear = VestEnable && n >= 0 && n < kSlots && g_nearDistV[h] <= SlotReach(n) * 1.4f;
            const bool weaponNear = WeaponHolsterExperimental && InterlockedCompareExchange(&g_wNearV[h], 0, 0) >= 0;
            const float ud = g_uvDistV[h];
            const bool uvNear = UvLampEnable && ud >= 0.0f && ud <= UvLampReach * 1.4f;
            owned[h] = vestNear || weaponNear || uvNear;
        }
        if (!down[h]) { owned[h] = false; }
        return owned[h] || InterlockedCompareExchange(&g_editDragV[h], 0, 0) >= 0 || InterlockedCompareExchange(&g_wDragV[h], 0, 0) >= 0 ||
               InterlockedCompareExchange(&g_uvDragV[h], 0, 0) >= 0;
    }
    if (!VestEnable) { owned[h] = false; InterlockedExchange(&g_uvWantV[h], 0); return false; }
    float sq = 0.0f;
    const bool ok = GetControllerSqueeze(h ? kLeftHand : kRightHand, sq);
    const bool was = down[h];
    if (ok) { down[h] = was ? sq >= 0.35f : sq >= 0.5f; }
    // THE UV LAMP (U2, Jay after test 4: "the trigger both grabs and turns the UV lamp on. This way, the grip doesn't accidentally grab
    // anything else such as a shoulder holster or a utility item on the vest"): the TRIGGER within its reach, with an empty, free hand,
    // takes it (pulled at 0.5, let go at 0.35); it is lit while the trigger stays pulled (VestPadL2Final) and goes back when it is let
    // go. The grip near the lamp does nothing to it.
    {
        static bool tDown[2] = {};
        float t = 0.0f;
        const bool tOk = GetControllerTrigger(h ? kLeftHand : kRightHand, t);
        const bool tWas = tDown[h];
        if (tOk) { tDown[h] = tWas ? t >= 0.35f : t >= 0.5f; }
        const bool want = InterlockedCompareExchange(&g_uvWantV[h], 0, 0) != 0;
        if (tDown[h] && !tWas && !want) {
            const float ud = g_uvDistV[h];
            if (UvLampEnable && InterlockedCompareExchange(&g_uvOwnedV, 0, 0) && ud >= 0.0f && ud <= uvlamp::kNearMissM) {
                uvlamp::Pull u;
                u.left = h == 1;
                u.lampM = ud;
                u.reachM = UvLampReach;
                u.temple = h == 1 && HolsterHeadOwnsL2();
                u.gripDown = down[h];
                u.slotM = g_nearDistV[h];
                u.inSlot = VestZoneOf(h) >= 0;
                u.blocked = blocked;
                u.empty = InterlockedCompareExchange(&g_handEmptyV[h], 0, 0) != 0;
                u.busy = InterlockedCompareExchange(&g_busyV[h], 0, 0) != 0;
                u.lampFree = InterlockedCompareExchange(&g_uvHeldV, 0, 0) < 0 && !InterlockedCompareExchange(&g_uvWantV[1 - h], 0, 0);
                const uvlamp::Take take = uvlamp::Decide(u);
                if (take == uvlamp::Take::Yes) { InterlockedExchange(&g_uvWantV[h], 1); }
                static int s_miss[2] = {};
                if (take == uvlamp::Take::Yes || s_miss[h]++ < 40) {
                    LOG("[UVLAMP] TRIGGER %s hand %.3f m from the lamp (reach %.2f%s): %s", h ? "LEFT" : "RIGHT", static_cast<double>(ud),
                        static_cast<double>(UvLampReach), h ? " + 0.03 to spare" : "", uvlamp::Why(take));
                }
            }
        } else if (want && !tDown[h]) {
            InterlockedExchange(&g_uvWantV[h], 0);
        }
    }
    if (down[h] && !was) {
        owned[h] = false;
        // Test vest-15: the vest now decides FIRST (ovr2xr.cpp calls it ahead of the holsters, loot, lids and push-grab). Test 14 lost
        // nearly every press at a slot: loot's severed-limb query withholds every fresh grip while it is pending, and the left hip pouch
        // (r 0.15) overlaps the lower-left slot - both made `blocked` true at the edge, the only moment the vest looks.
        const bool busy = InterlockedCompareExchange(&g_busyV[h], 0, 0) != 0;
        const bool empty = InterlockedCompareExchange(&g_handEmptyV[h], 0, 0) != 0;
        int z = VestZoneOf(h);
        bool grace = false;
        if (z < 0 && GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_lastZoneMs[h], 0, 0)) <= kZoneGraceMs) {
            z = static_cast<int>(InterlockedCompareExchange(&g_lastZoneV[h], 0, 0));
            // test 5 (Jay: "constant grabbing issues ... grabbing the medkit or a grenade by accident"): the grace took from a slot with the
            // hand 0.5 m away (a hand swinging past the chest, then a grip for something else). Now only while the hand is still at THAT
            // slot, within 1.5x its reach.
            const float nd = g_nearDistV[h];
            if (z >= 0 && (static_cast<int>(InterlockedCompareExchange(&g_nearV[h], 0, 0)) != z || nd < 0.0f || nd > SlotReach(z) * 1.5f || SlotIsKit(z))) { z = -1; }
            grace = z >= 0;
        }
        // WEAPONS HP3: an empty hand on the other hand's weapon keeps its press unless it is clearly nearer to the slot
        const bool weapons = !blocked && !busy && z >= 0 && empty && HandPassKeepsPress(h, g_nearDistV[h], kSlotNames[z]);
        float t = 0.0f;
        GetControllerTrigger(h ? kLeftHand : kRightHand, t);
        // WEAPONS HL1: a free slot could only refuse the selected quick item: the press goes on to the next owner (trigger + grip = a medkit, as before)
        const bool unfit = z >= 0 && t < 0.5f && InterlockedCompareExchange(&g_slotIdV[z], 0, 0) < 0 && InterlockedCompareExchange(&g_selUnfitV, 0, 0) != 0;
        if (!blocked && !busy && z >= 0 && empty && !weapons && !unfit) {
            InterlockedExchange(&g_evt[h].zone, z);
            InterlockedExchange(&g_evt[h].trig, t >= 0.5f ? 1 : 0);
            InterlockedIncrement(&g_evt[h].seq);
            owned[h] = true;
        }
        // [VEST] PRESS: every press near a slot says what it did - test 14 had no line for a refused press.
        const float nd = g_nearDistV[h];
        static volatile LONG s_lines = 0;
        if ((owned[h] || (nd >= 0.0f && nd <= 0.30f)) && InterlockedIncrement(&s_lines) <= 6000) {
            LOG("[VEST] PRESS %s hand: %s | zone %d%s, nearest slot %d at %.3f m (reach %.2f) | hand empty %d, busy %d, blocked %d",
                h ? "LEFT" : "RIGHT", owned[h] ? "TAKEN" : blocked ? "not taken - blocked (an in-game menu)" : busy ? "not taken - this hand is busy with a vest item"
                : unfit && empty ? "passed on - the slot is free and the selected quick item does not go on the vest"
                : weapons ? "left to the weapon in the other hand"
                : !empty ? "not taken - the hand is not empty (holds an item / a loose item)" : "not taken - no slot within reach",
                z, grace ? " (just left it - grace)" : "", static_cast<int>(InterlockedCompareExchange(&g_nearV[h], 0, 0)),
                static_cast<double>(nd), static_cast<double>(z >= 0 ? SlotReach(z) : SlotReach(0)), empty ? 1 : 0, busy ? 1 : 0, blocked ? 1 : 0);
        }
    }
    if (!down[h]) { owned[h] = false; }
    const bool res = owned[h] || (down[h] && InterlockedCompareExchange(&g_busyV[h], 0, 0) != 0);
    if ((g_pressOwnedV[h] != 0) != res) { InterlockedExchange(&g_pressOwnedV[h], res ? 1 : 0); }
    return res;
}

void VestPadL2Final(unsigned char* p, bool gameMenu)
{
    if (!p) { return; }
    // U2: the trigger that took the lamp lights it - L2 255 while it stays pulled, once the game has the UV lamp selected (before that
    // L2 is 0: the hook, still the quick item, must not fire). The RIGHT hand's trigger is not R2 meanwhile (no punch). uvlamp_logic.h.
    uvlamp::PadIn in;
    in.wantR = InterlockedCompareExchange(&g_uvWantV[0], 0, 0) != 0;
    in.wantL = InterlockedCompareExchange(&g_uvWantV[1], 0, 0) != 0;
    in.lit = InterlockedCompareExchange(&g_uvLitOkV, 0, 0) != 0;
    in.menu = gameMenu;
    in.now = GetTickCount64();
    in.letGoAt = static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_uvBackV, 0, 0));
    in.l2 = p[0x08];
    in.r2 = p[0x09];
    uvlamp::Pad st;
    st.muteL2 = InterlockedCompareExchange(&g_uvMuteL2V, 0, 0) != 0;
    st.muteR2 = InterlockedCompareExchange(&g_uvMuteR2V, 0, 0) != 0;
    const uvlamp::Pad was = st;
    const uvlamp::PadOut o = uvlamp::PadStep(st, in);
    if (st.muteL2 != was.muteL2 || in.wantR || in.wantL) { InterlockedExchange(&g_uvMuteL2V, st.muteL2 ? 1 : 0); }
    if (st.muteR2 != was.muteR2) { InterlockedExchange(&g_uvMuteR2V, st.muteR2 ? 1 : 0); }
    p[0x08] = static_cast<unsigned char>(o.l2);
    p[0x09] = static_cast<unsigned char>(o.r2);
    static bool s_waits = false;
    static int s_n = 0;
    if (o.waits != s_waits && s_n++ < 40) {
        LOG("[UVLAMP] %s", o.waits ? "the bumper waits: the lamp is still the quick item" : "the bumper is the grapple's again (or let go)");
    }
    s_waits = o.waits;
    InterlockedExchange(&g_uvL2V, gameMenu ? 0 : p[0x08]);
}

bool UvLampNear(int h)
{
    const float d = h >= 0 && h <= 1 ? g_uvDistV[h] : -1.0f;
    return UvLampEnable && InterlockedCompareExchange(&g_uvOwnedV, 0, 0) && d >= 0.0f && d <= UvLampReach + 0.09f;
}
int UvLampHeldBy() { return static_cast<int>(InterlockedCompareExchange(&g_uvHeldV, 0, 0)); }

// Test 7: six holds (2.6 - 10.5 s) found no light object near the player or under it - the game's UV light hangs off the camera and
// its beam follows LookController's pitch ([HEADLAMP]). So while the lamp is in a hand its beam takes that hand's pitch (the controller's
// forward, -Z), not the head's: it tilts up and down with the lamp. Its yaw stays the body's (the head's).
bool UvLampBeamHand = true;
bool UvLampAimPitch(float* deg)
{
    if (InterlockedCompareExchange(&g_beamLive, 0, 0)) { return false; }   // UL3: the beam is the lamp's own; the look stays the head's
    if (!UvLampBeamHand || !UvLampInHand || !UvLampEnable || !deg || UvLampHeldBy() < 0) { return false; }
    const LONG64 at = InterlockedCompareExchange64(&g_uvAimMs, 0, 0);
    if (at == 0 || GetTickCount64() - static_cast<ULONGLONG>(at) > 250) { return false; }   // the drawn lamp's lens, this moment
    *deg = g_uvAimDeg;
    return std::isfinite(*deg);
}

bool VestOwnsPress(int hand) { return VestEnable && InterlockedCompareExchange(&g_pressOwnedV[hand ? 1 : 0], 0, 0) != 0; }

void VestPadByte(unsigned char* p, bool gameMenu)
{
    if (gameMenu) { return; }
    const LONG64 now = static_cast<LONG64>(GetTickCount64());
    if (now < InterlockedCompareExchange64(&g_healUntil, 0, 0)) { *reinterpret_cast<uint32_t*>(p) |= 0x40u; }
    if (now < InterlockedCompareExchange64(&g_useUntil, 0, 0) && !ThrowableHoldsL2()) { p[0x08] = 255; }
}

// Physics fork test 2 log: crafting parts let go 0.09 - 0.22 m from a belt slot, and grenades let go at the belt, fell to the ground
// (the slot reach is 0.07 m, the belt slots were never a stow, the pouch takes only medkits). Near the body = into the inventory.
float VestBodyStowM = 0.25f;
bool VestNearBody(int hand, float slowerMps)
{
    if (!VestEnable) { return false; }
    const int h = hand ? 1 : 0;
    if (GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_zoneMs[h], 0, 0)) > 250) { return false; }
    const float d = g_nearDistV[h];
    if (!(d >= 0.0f && d <= VestBodyStowM)) { return false; }
    if (slowerMps <= 0.0f) { return true; }
    float v[3];
    return FistSwapHandVelocity(h, v) && std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) < slowerMps;   // a throw is fast
}

bool VestThrowFeed(uintptr_t* entry, bool* inZone)
{
    static uintptr_t s_last = 0;
    static bool s_saw = false;
    const uintptr_t e = reinterpret_cast<uintptr_t>(InterlockedCompareExchangePointer(&g_throwEntryV, nullptr, nullptr));
    if (!e) { s_last = 0; s_saw = false; return false; }
    if (e != s_last) { s_last = e; s_saw = false; }
    if (ThrowableBusy()) { s_saw = true; }
    *entry = e;
    // put back = let go at the slot (the tight reach, not the sticky press zone: a throw from close to the chest stays a throw)
    const int th = InterlockedCompareExchange(&g_throwHandV, 0, 0) ? 1 : 0;
    *inZone = !s_saw || (VestZoneOf(th) >= 0 && InterlockedCompareExchange(&g_tightZoneV[th], 0, 0) >= 0) ||
              HolsterInSatchel(th) ||   // test 49: let go at the satchel = into the inventory (Jay: grab and store the rest)
              VestNearBody(th, 1.5f);   // physics fork test 2: let go slowly near the vest / belt = back into the inventory
    return true;
}

// Test vest-21: lidhand's let-go of a carried item at the WAIST POUCH (zone 4) stows it only for a medkit (the pouch holds medkits);
// it dropped every item there before, so a carried medkit let go at the pouch fell to the ground.
bool VestCarriedIsMedkit(int hand)
{
    return hand >= 0 && hand <= 1 && g_cg[hand].item && g_cg[hand].kind == kMedkit;
}

bool VestLeftThrowActive()
{
    return InterlockedCompareExchangePointer(&g_throwEntryV, nullptr, nullptr) != nullptr && InterlockedCompareExchange(&g_throwHandV, 0, 0) == 1;
}

void VestGameTick(uintptr_t player, void* vis)
{
    static bool wasOn = false;
    if (!VestEnable) {
        if (wasOn) {
            for (int h = 0; h < 2; ++h) { if (g_ctl[h].state != kIdle) { EndHand(h, "vest turned off"); } }
            for (Slot& s : g_slots) { s.want = false; ApplySlotVisibility(s); }
            wasOn = false;
        }
        return;
    }
    wasOn = true;
    void* level = nullptr;
    if (!player || !PromptModelPlayerLevel(reinterpret_cast<void*>(player), &level)) { return; }
    if (player != g_player || level != g_level) {
        if (g_player) { LOG("[VEST] player or level changed - slot models are made again (assignments kept)"); }
        ResetVisuals("vest player or level changed");
        if (g_uv.carry.active) { HandCarryForget(g_uv.carry, "uv lamp: player or level changed"); }
        for (HandVis& hv : g_uv.hand) { if (hv.carry.active) { HandCarryForget(hv.carry, "uv lamp: player or level changed"); } }
        g_uv = UvLamp{};
        g_probe.phase = 0;
        InterlockedExchange(&g_uvHeldV, -1);
        InterlockedExchange(&g_uvLitOkV, 0);   // UL1d: a load with the lamp in the hand left it "may light" for the next take
        InterlockedExchange64(&g_uvBackV, 0);
        for (int h = 0; h < 2; ++h) { InterlockedExchange(&g_uvWantV[h], 0); }
        for (int h = 0; h < 2; ++h) {
            g_ctl[h] = HandCtl{};
            // Test vest-11: the reset zeroed the seen count while the pad's count was not - the last grip before a death REPLAYED at
            // the load (it put the selected quick item, sugar, on a slot; it fired draws and drops). The count is taken over instead.
            g_ctl[h].seenSeq = InterlockedCompareExchange(&g_evt[h].seq, 0, 0);
            InterlockedExchange(&g_busyV[h], 0);
        }
        g_stow.pending = false;
        InterlockedExchangePointer(&g_throwEntryV, nullptr);
        g_quick = Quick{};
        g_player = player;
        g_level = level;
        g_levelMs = GetTickCount64();
        static bool s_fromFile = false;
        if (!s_fromFile) {   // the first level of this session: last session's vest (holsterkeep.h)
            s_fromFile = true;
            const holsterkeep::Data& d = HolsterKeepLoaded();
            for (int z = 0; z < kSlots; ++z) {
                const holsterkeep::Vest& v = d.v[z];
                if (v.id < 0 || g_slots[z].id >= 0 || v.kind <= kNone || v.kind > kThrowable) { continue; }
                if (armory::FakeFirecrackerId(v.id)) {
                    LOG("[VEST] %s slot: item ID %d is a leftover grenade with the firecracker's model - taken off the vest", kSlotNames[z], v.id);
                    continue;
                }
                Slot& s = g_slots[z];
                s.id = v.id;
                s.type = v.type;
                s.kind = v.kind;
                strncpy_s(s.mesh, v.mesh, _TRUNCATE);
                s.want = true;
                InterlockedExchange(&g_slotIdV[z], v.id);
                LOG("[VEST] %s slot: item ID %d (%s) kept from the last session", kSlotNames[z], v.id, KindName(v.kind));
            }
        }
    }
    for (int z = 0; z < kSlots; ++z) {
        holsterkeep::Vest v;
        v.id = g_slots[z].id;
        v.type = g_slots[z].type;
        v.kind = g_slots[z].kind;
        strncpy_s(v.mesh, g_slots[z].mesh, _TRUNCATE);
        HolsterKeepVest(z, v);
    }
    // [SPECIAL] census (Jay after test vest-11: the UV lamp and the grapple are "locked behind a menu"; the UV lamp should go on a wrist).
    // The UV lamp's item type / ID are not known yet: every change of the game's selected quick item is logged (ID, type, kind, count),
    // so selecting the UV lamp and the hook in the game's menu names them. Throttled to changes only.
    {
        static uintptr_t s_lastSel = 1;
        const uintptr_t sel = SelectedEquip(player);
        static ULONGLONG s_fitAt = 0;
        if (sel != s_lastSel || GetTickCount64() - s_fitAt >= 500) {   // Assign's own rule; its model can be learned later
            s_fitAt = GetTickCount64();
            char cls[96];
            InterlockedExchange(&g_selUnfitV, sel && Classify(sel, ItemTypeOf(sel), LearnedMesh(ItemIdOf(sel)), cls, sizeof(cls)) == kNone ? 1 : 0);
        }
        if (sel != s_lastSel) {
            s_lastSel = sel;
            if (sel && ItemTypeOf(sel) == kHookType) { g_hookEntry = sel; g_hookPlayer = player; }
            if (sel) {
                int n = 0;
                RefreshInventory();
                const int id = ItemIdOf(sel);
                for (int k = 0; k < g_invCount; ++k) { if (g_invId[k] == id) { n += g_invN[k]; } }
                LOG("[SPECIAL] the game's selected quick item is now %p: item ID %d, type %d, count %d%s", reinterpret_cast<void*>(sel), id,
                    ItemTypeOf(sel), n, ItemTypeOf(sel) == kHookType ? " (the GRAPPLING HOOK)" : "");
            } else {
                LOG("[SPECIAL] the game's selected quick item is now none");
            }
        }
    }
    {
        const bool idle = g_ctl[0].state == kIdle && g_ctl[1].state == kIdle && g_uv.held < 0;
        SelectionBack(player, idle, GetTickCount64());
        LampNeverStays(player, idle, GetTickCount64());
    }
    void* body = const_cast<void*>(BoneProbeCapturedModel());
    if (!body || !Bones(body)) { return; }
    const ULONGLONG now = GetTickCount64();
    // THE BODY FRAME (Jay after test vest-10: "make sure the holsters are actually stuck to the body model"): every slot, its model and
    // its edit marker live on the chest bone; the hands are measured from their drawn holders. No head frame anywhere.
    const bool frameOk = BodyAxes(body);
    for (int h = 0; h < 2; ++h) {
        float l[3];
        int nearIdx = -1;
        float nd = -1.0f;
        if (frameOk && HandLocal(body, h, l)) {
            float bd = 1e9f;
            for (int i = 0; i < kSlots; ++i) {
                if (SlotBlocked(i)) { continue; }   // test 33: a pistol sits there - the press is the weapon holster's
                float c[3];
                SlotOff(i, c);
                const float dx = l[0] - c[0], dy = l[1] - c[1], dz = l[2] - c[2];
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d < bd) { bd = d; nearIdx = i; }
            }
            nd = bd;
            for (int k = 0; k < 3; ++k) { g_handLocalV[h][k] = l[k]; }
        }
        g_nearDistV[h] = nd;
        InterlockedExchange(&g_nearV[h], nearIdx);
        // sticky: once in a slot the hand stays in it until kStickyExit x its reach (the squeeze itself moves the hand)
        static int stick[2] = { -1, -1 };
        int zone = -1;
        if (stick[h] >= 0 && SlotBlocked(stick[h])) { stick[h] = -1; }
        if (nearIdx >= 0 && stick[h] >= 0) {
            float c[3];
            SlotOff(stick[h], c);
            const float dx = l[0] - c[0], dy = l[1] - c[1], dz = l[2] - c[2];
            if (std::sqrt(dx * dx + dy * dy + dz * dz) <= SlotReach(stick[h]) * StickyExit(stick[h])) { zone = stick[h]; }
        }
        if (zone < 0 && nearIdx >= 0 && nd <= SlotReach(nearIdx)) { zone = nearIdx; }
        if (zone < 0 && stick[h] >= 0) {
            InterlockedExchange(&g_lastZoneV[h], stick[h]);
            InterlockedExchange64(&g_lastZoneMs[h], static_cast<LONG64>(now));
        }
        stick[h] = zone;
        InterlockedExchange(&g_zoneV[h], zone);
        InterlockedExchange(&g_tightZoneV[h], nearIdx >= 0 && nd <= SlotReachTight(nearIdx) ? nearIdx : -1);
        InterlockedExchange64(&g_zoneMs[h], static_cast<LONG64>(now));
    }
    // slot models follow their slot (a drag, a reset, the frame latched)
    for (int z = 0; z < kSlots; ++z) {
        Slot& s = g_slots[z];
        if (s.id < 0 || !frameOk) { continue; }
        float rel[12];
        SlotRel(z, rel);
        if (!s.relOk || memcmp(rel, s.rel, sizeof(rel)) != 0) {
            memcpy(s.rel, rel, sizeof(rel));
            s.relOk = true;
            if (s.carry.active) { HandCarrySetWorldLocal(s.carry, s.rel); }
        }
    }
    UvLampTick(player, body, frameOk, now);   // the UV lamp on the collarbone (it takes its editor press before the vest's)
    // HOLSTER EDIT (vest part): grab a slot (its model, or the marker of an empty one) and drag it; the torso keeps it on the body.
    {
        static bool editWas = false;
        if (HolsterEditMode && frameOk) {
            for (int h = 0; h < 2; ++h) {
                static bool down[2] = {};
                static int drag[2] = { -1, -1 }, hover[2] = { -1, -1 };
                static float offAt[2][3], handAt[2][3];
                static ULONGLONG tickAt[2] = {};
                if (g_ctl[h].state != kIdle || InterlockedCompareExchange(&g_wDragV[h], 0, 0) >= 0 || InterlockedCompareExchange(&g_uvDragV[h], 0, 0) >= 0) { continue; }
                const float sq = Squeeze(h);
                const bool was = down[h];
                down[h] = was ? sq >= 0.35f : sq >= 0.5f;
                float l[3];
                if (!HandLocal(body, h, l)) { continue; }
                if (drag[h] < 0) {
                    const int n = static_cast<int>(g_nearV[h]);
                    const int hv = n >= 0 && n < kSlots && g_nearDistV[h] <= SlotReach(n) * 1.4f ? n : -1;
                    if (hv != hover[h]) {
                        if (hv >= 0) { Pulse(h, 0.3f, 20); }
                        hover[h] = hv;
                    }
                    // a weapon slot nearer than this vest slot is the weapon editor's (BodyHolsterTick ran first this tick)
                    const int wn = static_cast<int>(InterlockedCompareExchange(&g_wNearV[h], 0, 0));
                    const bool weaponNearer = wn >= 0 && g_wDistV[h][wn] >= 0.0f && g_wDistV[h][wn] < g_nearDistV[h];
                    if (down[h] && !was && hv >= 0 && !weaponNearer) {
                        drag[h] = hv;
                        SlotOff(hv, offAt[h]);
                        for (int k = 0; k < 3; ++k) { handAt[h][k] = l[k]; }
                        tickAt[h] = now;
                        InterlockedExchange(&g_editDragV[h], hv);
                        Pulse(h, 0.7f, 40);
                        LOG("[VEST] HOLSTER EDIT: %s hand GRABBED the %s slot (body offset %.3f %.3f %.3f)", h ? "LEFT" : "RIGHT",
                            kSlotNames[hv], offAt[h][0], offAt[h][1], offAt[h][2]);
                    }
                } else {
                    const int z = drag[h];
                    float o[3] = { offAt[h][0] + l[0] - handAt[h][0], offAt[h][1] + l[1] - handAt[h][1], offAt[h][2] + l[2] - handAt[h][2] };
                    const bool pushed = LimitToBody(o);
                    for (int k = 0; k < 3; ++k) { VestSlotOff[z][k] = o[k] - kDefaultOff[z][k]; }
                    if (now - tickAt[h] >= 200) { tickAt[h] = now; Pulse(h, pushed ? 0.35f : 0.1f, pushed ? 15 : 8); }
                    if (!down[h]) {
                        drag[h] = -1;
                        InterlockedExchange(&g_editDragV[h], -1);
                        Pulse(h, 0.6f, 40);
                        LOG("[VEST] HOLSTER EDIT: %s hand SET the %s slot at body offset %.3f %.3f %.3f (right / up / forward of the "
                            "chest bone)%s", h ? "LEFT" : "RIGHT", kSlotNames[z], o[0], o[1], o[2],
                            pushed ? " - kept on the body (the torso limit moved it)" : "");
                    }
                }
            }
            // markers on the empty slots, so every slot can be seen and grabbed
            for (int z = 0; z < kSlots; ++z) { ShowMarker(z, body, g_slots[z].id < 0); }
            editWas = true;
        } else if (editWas) {
            for (int z = 0; z < kSlots; ++z) { ShowMarker(z, body, false); }
            for (int h = 0; h < 2; ++h) { InterlockedExchange(&g_editDragV[h], -1); }
            editWas = false;
        }
        if (HolsterEditMode) {   // nothing else of the vest runs while editing (no draws, no uses)
            for (Slot& sl : g_slots) { ApplySlotVisibility(sl); }
            return;
        }
    }
    // the satchel: a hand carrying something (a loose item, a drawn vest item) feels it - let go there = into the inventory
    for (int h = 0; h < 2; ++h) {
        const bool carrying = LidHandCarrying(h) || g_ctl[h].state == kHolding || g_ctl[h].state == kThrowing;
        float l[3] = {};
        const bool in = carrying && HolsterInSatchel(h) && HandLocal(body, h, l);
        HolsterStayBuzz(h, kBuzzSatchel, in ? 0 : -1, l, 0.8f, 30);
    }
    for (int h = 0; h < 2; ++h) {
        const bool empty = FistSwapHandEmpty(player, h) && !LidHandCarrying(h);
        InterlockedExchange(&g_handEmptyV[h], empty ? 1 : 0);
    }
    bool anySlot = false;
    for (const Slot& s : g_slots) { anySlot = anySlot || s.id >= 0; }
    const bool consuming = g_ctl[0].state == kConsuming || g_ctl[1].state == kConsuming || g_ctl[0].state == kThrowing ||
                           g_ctl[0].state == kCarryTaking || g_ctl[1].state == kCarryTaking;
    if ((anySlot && now - g_invAt >= 500) || (consuming && now - g_invAt >= 150)) {
        if (RefreshInventory()) {
            for (int z = 0; z < kSlots; ++z) {
                Slot& s = g_slots[z];
                if (s.id < 0) { continue; }
                const bool inUse = (g_ctl[0].slot == z && g_ctl[0].state != kIdle) || (g_ctl[1].slot == z && g_ctl[1].state != kIdle);
                s.zeroReads = s.count <= 0 ? s.zeroReads + 1 : 0;
                if (now - g_levelMs < 10000) { s.zeroReads = 0; }   // the inventory is still filling after a load
                if (s.zeroReads >= 3 && !inUse) {
                    LOG("[VEST] %s slot: item ID %d is no longer in the inventory - slot cleared", kSlotNames[z], s.id);
                    ClearSlot(z, "vest item left the inventory");
                }
            }
        }
    }

    // a carried world item stowed at a slot (lidhand)
    if (g_stow.pending) {
        g_stow.pending = false;
        RefreshInventory();
        uintptr_t entry = 0;
        for (int i = 0; i < g_invCount; ++i) { if (g_invId[i] == g_stow.id && g_invN[i] > 0) { entry = g_invE[i]; break; } }
        Assign(g_stow.zone, g_stow.hand, body, entry, g_stow.id, g_stow.mesh, "a world item stowed by hand");
    }

    for (int h = 0; h < 2; ++h) {
        HandCtl& c = g_ctl[h];
        // haptics: a hand held at a slot (empty, or with something for it) is told once
        {
            const int zNow = VestZoneOf(h);
            const bool carryingLoose = LidHandCarrying(h);
            float l[3] = {};
            const bool tell = zNow >= 0 && (InterlockedCompareExchange(&g_handEmptyV[h], 0, 0) != 0 || c.state == kHolding || carryingLoose) && HandLocal(body, h, l);
            // test vest-10: a FREE slot is where a loose item will stow (strong); a full one buzzes weakly (let go there = not stowed).
            const bool free = tell && g_slots[zNow].id < 0;
            HolsterStayBuzz(h, kBuzzVest, tell ? zNow : -1, l, carryingLoose ? (free ? 1.0f : 0.25f) : (free ? 0.5f : 0.75f), carryingLoose ? 35 : 25);
        }
        // the pad's grip press at a slot
        const LONG seq = InterlockedCompareExchange(&g_evt[h].seq, 0, 0);
        if (seq != c.seenSeq) {
            c.seenSeq = seq;
            const int z = static_cast<int>(InterlockedCompareExchange(&g_evt[h].zone, 0, 0));
            const bool trig = InterlockedCompareExchange(&g_evt[h].trig, 0, 0) != 0;
            if (c.state == kIdle && z >= 0 && z < kSlots) {
                if (g_slots[z].id >= 0) {
                    Draw(h, z, body, player);
                } else {
                    RefreshInventory();
                    int id = -1;
                    uintptr_t entry = 0;
                    if (trig) {
                        entry = FirstMedkit(&id);
                        Assign(z, h, body, entry, id, nullptr, "trigger + grip: a medkit");
                    } else {
                        entry = SelectedEquip(player);
                        id = ItemIdOf(entry);
                        Assign(z, h, body, entry, id, nullptr, "grip: the selected quick item");
                    }
                }
            }
        }
        // A LOOSE ITEM CARRIED BY HAND (lidhand; world / loot box): "pick it up for immediate use" (Jay 2026-12-11) - the same gestures
        // as a drawn vest item; the use takes it into the inventory first (lidhand's satchel take), then the game's use.
        if (c.state == kIdle) {
            CarryGesture& g = g_cg[h];
            void* item = LidHandCarriedItem(h);
            if (!item) {
                g = CarryGesture{};
            } else {
                if (item != g.item) {
                    g = CarryGesture{};
                    g.item = item;
                    if (LidHandCarriedInfo(h, &g.id, &g.type, g.mesh, sizeof(g.mesh))) {
                        // type + mesh only (the descriptor's class name is not returned; Classify's medkit / throwable tests need none)
                        // the same rules as a vest slot (ClassifyDesc): type 2 = a medkit by its model, else food; throwables by the
                        // mask; boosters by name; ANYTHING ELSE no gesture (it was "food" before - a carried crafting part brought near
                        // the face was taken and force-selected by SelectEquip's fallback)
                        if (g.type == kMedkitType) {
                            const bool kit = !g.mesh[0] || ContainsI(g.mesh, "first_aid") || ContainsI(g.mesh, "medkit") || ContainsI(g.mesh, "med_kit");
                            g.kind = kit ? kMedkit : kFood;
                        }
                        else if (g.type != kHookType && IsThrowableType(g.type)) { g.kind = kThrowable; }
                        else if (g.type == kBoosterType || ContainsI(g.mesh, "boost") || ContainsI(g.mesh, "inhal")) { g.kind = kBooster; }
                        else { g.kind = kNone; }
                        if (g.mesh[0]) { Learn(g.id, g.mesh, "a carried world item"); }
                    } else {
                        g.kind = kNone;
                    }
                    LOG("[VEST] %s hand carries a loose item %p: item ID %d, type %d, model %s -> %s", h ? "LEFT" : "RIGHT", item, g.id,
                        g.type, g.mesh[0] ? g.mesh : "?",
                        g.kind == kNone ? "no use gesture (not a consumable)"
                        : g.kind == kThrowable ? (VestInstantThrow ? "throwable - READIED NOW: let go to throw (at a free vest slot = onto the slot)"
                                                                   : "throwable - no vest use (let go = drop)")
                                               : KindName(g.kind));
                    // INSTANT THROW (test vest-19, Jay: "pick up a molotov with my left hand, and immediately throw it ... Whether they are
                    // found in a loot container, on the ground in the open world, or from our armory"): a carried throwable goes into the
                    // inventory now and is readied in this hand like a vest draw - the grip's release throws it.
                    if (g.kind == kThrowable && VestInstantThrow) {
                        if (!ThrowableHandEnable || ThrowableBusy()) {
                            LOG("[VEST] %s hand: carried throwable NOT readied (%s) - let go = drop", h ? "LEFT" : "RIGHT",
                                !ThrowableHandEnable ? "throwable_hand_enable is off" : "another throw is live");
                        } else {
                            LidHandRequestUse(h);
                            g_taken[h] = TakenEvt{};
                            c.state = kCarryTaking;
                            c.slot = -1;
                            c.id = g.id;
                            c.kind = kThrowable;
                            c.t0 = now;
                            strncpy_s(c.carryMesh, g.mesh, _TRUNCATE);
                            InterlockedExchange(&g_busyV[h], 1);
                            g.kind = kNone;   // no second fire on the same item
                        }
                    }
                }
                bool fire = false;
                const char* how = "";
                const float t = Trigger(h);
                const bool trigDown = g.trigWas ? t >= 0.35f : t >= 0.6f;
                const bool trigPressed = trigDown && !g.trigWas;
                g.trigWas = trigDown;
                const bool atMouth = MouthDistance(h) < VestMouthRadius;
                if (g.kind == kMedkit) {
                    if (trigDown) {
                        if (!g.trigSince) { g.trigSince = now; }
                        if (now - g.trigSince >= static_cast<ULONGLONG>(VestMedkitHoldMs < 0 ? 0 : VestMedkitHoldMs)) { fire = true; how = "carried medkit trigger held"; }
                    } else {
                        g.trigSince = 0;
                    }
                } else if (g.kind == kBooster) {
                    if (atMouth && trigPressed) { fire = true; how = "carried booster at the mouth + trigger"; }
                } else if (g.kind == kFood) {
                    if (atMouth) {
                        if (!g.mouthSince) { g.mouthSince = now; Pulse(h, 0.25f, 15); }
                        if (now - g.mouthSince >= 150) { fire = true; how = "carried item brought to the mouth"; }
                    } else {
                        g.mouthSince = 0;
                    }
                }
                if (fire) {
                    LOG("[VEST] %s hand: %s (item ID %d) - taking it into the inventory for the use", h ? "LEFT" : "RIGHT", how, g.id);
                    LidHandRequestUse(h);
                    g_taken[h] = TakenEvt{};
                    c.state = kCarryTaking;
                    c.slot = -1;
                    c.id = g.id;
                    c.kind = g.kind;
                    c.t0 = now;
                    InterlockedExchange(&g_busyV[h], 1);
                    g = CarryGesture{};
                    g.item = item;   // no second fire on the same item
                    g.kind = kNone;
                }
            }
        }
        if (c.state == kIdle) { continue; }
        if (c.state == kThrowing && !c.inertDrop) {
            const int ih = ThrowableTakeInertDrop();
            if (ih == h) { c.inertDrop = true; } else if (ih >= 0) { g_ctl[ih].inertDrop = true; }
        }
        static Slot s_none;
        s_none = Slot{};
        Slot& s = (c.slot >= 0 && c.slot < kSlots) ? g_slots[c.slot] : s_none;
        switch (c.state) {
        case kCarryTaking: {
            if (g_taken[h].pending) {
                g_taken[h].pending = false;
                RefreshInventory();
                const uintptr_t entry = g_taken[h].entry ? g_taken[h].entry : EntryOf(c.id);
                if (!entry) {
                    EndHand(h, "*** the carried item was taken but its inventory entry was not found - it is in the inventory ***");
                } else if (c.kind == kThrowable) {
                    if (!ArmThrow(h, entry, c.id, c.carryMesh, body, player, CountOf(c.id), "a picked-up throwable")) {
                        EndHand(h, "picked-up throwable not readied - it is in the inventory");
                    }
                } else if (c.kind == kMedkit) {
                    SendHeal(h, now, "carried medkit");
                    BeginConsume(h, vis);
                } else {
                    if (!Use(h, player, vis, "carried item", entry)) { EndHand(h, "carried item not used - it is in the inventory"); }
                }
            } else if (now - c.t0 > 1000) {
                EndHand(h, "*** the carried item was not taken within 1 s ***");
            }
            break;
        }
        case kHolding: {
            if (Squeeze(h) < 0.35f) {
                const int zr = VestZoneOf(h);
                if (zr >= 0 && zr != c.slot && g_slots[zr].id < 0) {
                    const int from = c.slot;
                    Slot moved = g_slots[from];
                    ForgetVisual(g_slots[from].vis, g_slots[from].carry, "vest slot move");
                    const PromptModel keepFrom = g_slots[from].vis;
                    const PromptModel keepTo = g_slots[zr].vis;
                    char keepToMesh[128], keepFromMesh[128];
                    strncpy_s(keepToMesh, g_slots[zr].visMesh, _TRUNCATE);
                    strncpy_s(keepFromMesh, g_slots[from].visMesh, _TRUNCATE);
                    g_slots[zr] = Slot{};
                    g_slots[zr].id = moved.id;
                    g_slots[zr].kind = moved.kind;
                    g_slots[zr].type = moved.type;
                    strncpy_s(g_slots[zr].mesh, moved.mesh, _TRUNCATE);
                    g_slots[zr].entry = moved.entry;
                    g_slots[zr].count = moved.count;
                    g_slots[zr].vis = keepTo;
                    strncpy_s(g_slots[zr].visMesh, keepToMesh, _TRUNCATE);
                    SlotRel(zr, g_slots[zr].rel);
                    g_slots[zr].relOk = g_bOk;
                    g_slots[from] = Slot{};
                    g_slots[from].vis = keepFrom;
                    strncpy_s(g_slots[from].visMesh, keepFromMesh, _TRUNCATE);
                    if (keepFrom.object && PromptModelAlive(keepFrom)) { PromptModelSetVisible(keepFrom, false); }
                    InterlockedExchange(&g_slotIdV[from], -1);
                    InterlockedExchange(&g_slotIdV[zr], moved.id);
                    c.slot = zr;
                    MakeSlotVisual(zr, body);
                    LOG("[VEST] item ID %d moved: %s slot -> %s slot", moved.id, kSlotNames[from], kSlotNames[zr]);
                    EndHand(h, "let go on an empty slot - moved there");
                } else if (zr == c.slot || zr >= 0) {
                    EndHand(h, zr == c.slot ? "let go on its slot - put back" : "let go on a full slot - back to its own slot");
                } else if (HolsterInSatchel(h)) {
                    const int from = c.slot, id = s.id;
                    EndHand(h, "let go at the satchel - into the inventory");
                    ClearSlot(from, "vest item put in the satchel");
                    LOG("[VEST] item ID %d: %s slot cleared (it stays in the inventory)", id, kSlotNames[from]);
                } else {
                    // Jay 2026-12-11: "grip to hold like normal, so if the grip is released the item is dropped"
                    float W[12];
                    const bool haveW = HandWorld(body, h, W);
                    RefreshInventory();
                    char out[256] = "";
                    void* dropped = s.entry ? LidDropEntryAt(reinterpret_cast<void*>(player), reinterpret_cast<void*>(s.entry), 1,
                                                             haveW ? W : nullptr, out, sizeof(out))
                                            : nullptr;
                    if (!s.entry) { strcpy_s(out, "no inventory entry of it - nothing dropped"); }
                    RefreshInventory();
                    char why[384];
                    sprintf_s(why, "let go away from the vest - DROPPED: %s (count now %d)%s", out, s.count, dropped ? "" : " | back to its slot");
                    EndHand(h, why);
                }
                Pulse(h, 0.35f, 25);
                break;
            }
            const float t = Trigger(h);
            const bool trigDown = c.trigWas ? t >= 0.35f : t >= 0.6f;
            const bool trigPressed = trigDown && !c.trigWas;
            c.trigWas = trigDown;
            const float md = MouthDistance(h);
            const bool atMouth = md < VestMouthRadius;
            if (s.kind == kMedkit) {
                if (trigDown) {
                    if (!c.trigSince) { c.trigSince = now; }
                    if (now - c.trigSince >= static_cast<ULONGLONG>(VestMedkitHoldMs < 0 ? 0 : VestMedkitHoldMs)) {
                        SendHeal(h, now, "medkit trigger held");
                        BeginConsume(h, vis);
                    }
                } else {
                    c.trigSince = 0;
                }
            } else if (s.kind == kBooster) {
                if (atMouth && trigPressed) { Use(h, player, vis, "booster at the mouth + trigger", s.entry); }
            } else {
                if (atMouth) {
                    if (!c.mouthSince) {
                        c.mouthSince = now;
                        Pulse(h, 0.25f, 15);
                    }
                    if (now - c.mouthSince >= 150) { Use(h, player, vis, "brought to the mouth", s.entry); }
                } else {
                    c.mouthSince = 0;
                }
            }
            break;
        }
        case kThrowing: {
            const bool busy = ThrowableBusy();
            if (busy) {
                c.sawBusy = true;
                char m[128];
                HandMesh(vis, 0, m, sizeof(m));
                if (m[0] && !ContainsI(m, "fists")) { Learn(s.id, m, "readied in the hand"); }
            }
            if (c.sawBusy && !busy && c.inertDrop) {
                // Test vest-23: NOT activated - the item leaves the hand as an inert world item with the hand's motion (a toss, a drop
                // through a window), exactly as a weapon does; it can be batted and picked up again.
                c.inertDrop = false;
                RefreshInventory();
                const uintptr_t entry = EntryOf(c.id);
                float W[12], v[3] = { 0.0f, 0.0f, 0.0f };
                void* dropped = nullptr;
                char what[400] = "no entry / no hand pose";
                if (entry && RigDrawnHolderRead(h, W)) {
                    FistSwapHandVelocity(h, v);
                    const float hs = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                    const float boost = 1.0f + 0.8f * std::fmin(std::fmax((hs - 2.0f) / 4.0f, 0.0f), 1.0f);
                    for (float& x : v) { x *= boost; }
                    dropped = LidTossEntry(reinterpret_cast<void*>(player), reinterpret_cast<void*>(entry), 1, W, v, what, sizeof(what));
                    if (dropped) { FistSwapNoteAirborne(dropped, 25, 1.0f); }
                }
                LOG("[VEST] %s hand: unactivated throwable item ID %d let go -> INERT drop: %s", h ? "LEFT" : "RIGHT", c.id, what);
                EndHand(h, dropped ? "dropped inert (not activated)" : "*** the inert drop failed - the item stays in the inventory ***");
            } else if (c.sawBusy && !busy) {
                RefreshInventory();
                const int nowCount = c.slot >= 0 ? s.count : CountOf(c.id);
                if (nowCount >= c.countBefore && ThrowableLaunchedWithin(1500.0)) { break; }   // it flies: the game has not counted it off yet
                if (c.slot < 0 && nowCount >= c.countBefore) {   // a picked-up throwable not thrown: onto a free vest slot under the hand
                    const int zf = VestFreeZoneOf(h);
                    if (zf >= 0) { Assign(zf, h, body, EntryOf(c.id), c.id, c.carryMesh, "a picked-up throwable put on the vest"); }
                }
                EndHand(h, nowCount < c.countBefore ? "THROWN" : "throw put back / cancelled");
            } else if (!c.sawBusy && now - c.t0 > 1500) {
                const uintptr_t selNow = SelectedEquip(player);
                LOG("[VEST] throw never readied: the game's selected item now %p (the drawn entry %p, %s), on the quick row %d", reinterpret_cast<void*>(selNow),
                    reinterpret_cast<void*>(s.entry), selNow == s.entry ? "still selected" : "*** the selection did NOT hold ***", InQuickRow(player, s.entry));
                EndHand(h, "*** the throw never readied (throwable layer idle 1.5 s) ***");
            }
            break;
        }
        case kConsuming: {
            // Test vest-21 (Jay: "Sometimes using the healing item with the left hand, did not actually begin the heal"): a medkit whose
            // count has not dropped 1.5 s after the heal tap is tapped ONCE more (the first tap can land while the game is busy).
            if (c.kind == kMedkit && !c.healRetried && now - c.t0 > 1500 && CountOf(c.id) >= c.countBefore) {
                c.healRetried = true;
                const int tap = HolsterHipTapMs < 40 ? 40 : (HolsterHipTapMs > 250 ? 250 : HolsterHipTapMs);
                InterlockedExchange64(&g_healUntil, static_cast<LONG64>(now + tap));
                LOG("[VEST] %s hand: medkit not begun after 1.5 s - HEAL sent AGAIN | health %.1f (was %.1f)", h ? "LEFT" : "RIGHT",
                    HealthNow(), c.healthBefore);
            }
            for (int k = 0; k < 2; ++k) {
                char m[128];
                HandMesh(vis, k, m, sizeof(m));
                if (m[0] && strcmp(m, c.meshBefore[k]) != 0 && !ContainsI(m, "fists")) { Learn(c.id, m, "in the hand while used"); }
            }
            const int nowCount = CountOf(c.id);
            if (g_invCount >= 0 && nowCount < c.countBefore) {
                char why[96];
                sprintf_s(why, "USED (count %d -> %d)", c.countBefore, nowCount);
                EndHand(h, why);
            } else if (now - c.t0 > 5000) {
                char why[128];
                sprintf_s(why, "*** NOT USED - the count did not drop within 5 s *** (health %.1f -> %.1f)", c.healthBefore, HealthNow());
                EndHand(h, why);
            }
            break;
        }
        default: break;
        }
    }

    // slot models: (re)made when missing (a level change), visibility applied
    for (int z = 0; z < kSlots; ++z) {
        Slot& s = g_slots[z];
        if (s.id < 0) { continue; }
        // missing (a level change), or a copy of another mesh (a model learned after the assignment: set-mesh on a live copy does not
        // change it - test vest-11 - so the copy is made again)
        const bool stale = s.vis.object && s.carry.active && strcmp(s.visMesh, s.mesh) != 0;
        if ((!s.carry.active || stale) && s.relOk) {
            static ULONGLONG lastTry[kSlots] = {};
            if (now - lastTry[z] >= 1000) { lastTry[z] = now; MakeSlotVisual(z, body); }
        }
        ApplySlotVisibility(s);
    }
}

// ===== THE WEAPON SLOTS ON THE BODY MODEL (Jay after test vest-13: "move them freely just like ... the chest holsters"; "look over my
// shoulder and see the holster zone"; "weapons sticking straight up ... should be placed ... where my hands would naturally grip them",
// on the shoulders "upside down"). Each slot has a FRAME: the shoulders the chest bone in body axes (right / up / forward, the vest's
// latch), the thighs their own thigh bone (it follows the leg, seated or standing). The slot's centre is a point in that frame
// (WeaponSlotPos); the grab zone is measured from the drawn hand to that point, and the stored weapon hangs from it - one frame for both.
float WeaponSlotPos[4][3] = {};

namespace {

const char* const kWName[weaponholster::kSlots] = { "left shoulder", "right shoulder", "left thigh", "right thigh",
                                                     "chest pistol (left column)", "chest pistol (right column)", "left belt", "right belt" };
struct Hang { bool ok = false; float rot[9] = {}; float mhm[12] = {}; float dp[3] = {}; };   // dp: test vest-23, a bow's centre down the back
Hang g_hang[weaponholster::kSlots];
float g_legLocal[2][3] = { { 0, -1, 0 }, { 0, -1, 0 } };   // the thigh's knee direction in its own frame
bool g_legOk[2] = {};
int g_calf[2] = { -1, -1 };
void* g_calfOf = nullptr;
Marker g_wMarker[weaponholster::kBodySlots];
Marker g_quiver;   // test vest-21: the quiver - an arrow (or bolt) model on the right-shoulder slot while a bow / crossbow is held
char g_quiverMesh[64] = {};
uintptr_t g_wPlayer = 0;
void* g_wLevel = nullptr;

float Dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
void Cross3(const float a[3], const float b[3], float o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1]; o[1] = a[2] * b[0] - a[0] * b[2]; o[2] = a[0] * b[1] - a[1] * b[0];
}
// Gram-Schmidt on a 3x4's columns (scale and shear out; the handedness kept), translation kept.
void Ortho(const float m[12], float F[12])
{
    float x[3] = { m[0], m[4], m[8] }, y[3] = { m[1], m[5], m[9] }, z[3] = { m[2], m[6], m[10] };
    Norm3(x);
    float d = Dot3(x, y);
    for (int k = 0; k < 3; ++k) { y[k] -= d * x[k]; }
    Norm3(y);
    const float dx = Dot3(z, x), dy = Dot3(z, y);
    for (int k = 0; k < 3; ++k) { z[k] -= dx * x[k] + dy * y[k]; }
    Norm3(z);
    for (int r = 0; r < 3; ++r) { F[r * 4] = x[r]; F[r * 4 + 1] = y[r]; F[r * 4 + 2] = z[r]; F[r * 4 + 3] = m[r * 4 + 3]; }
}
float Det3(const float m[12])
{
    return m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
}
// test 33: the chest pistol and the belts (4..7) live in the vest's frame - the chest bone in body axes, like the shoulders.
bool OnChestFrame(int i) { return i < 2 || i >= weaponholster::kBodySlots; }
int WBone(int i) { return OnChestFrame(i) ? g_spine : (i == 2 ? g_lthigh : g_rthigh); }

// The slot's frame in the world (orthonormal, origin on its bone).
bool WFrame(void* body, int i, float F[12])
{
    if (OnChestFrame(i)) {
        float S[12], A[12] = {};
        if (!g_bOk || !ElemW(body, g_spine, S)) { return false; }
        for (int c = 0; c < 3; ++c) {
            for (int r = 0; r < 3; ++r) { A[r * 4 + c] = S[r * 4] * g_B[c] + S[r * 4 + 1] * g_B[3 + c] + S[r * 4 + 2] * g_B[6 + c]; }
        }
        A[3] = S[3]; A[7] = S[7]; A[11] = S[11];
        Ortho(A, F);
        return true;
    }
    float T[12];
    if (!ElemW(body, WBone(i), T)) { return false; }
    Ortho(T, F);
    return true;
}
void ToLocal(const float F[12], const float w[3], float l[3])
{
    const float d[3] = { w[0] - F[3], w[1] - F[7], w[2] - F[11] };
    for (int c = 0; c < 3; ++c) { l[c] = F[c] * d[0] + F[4 + c] * d[1] + F[8 + c] * d[2]; }
}
void ToWorld(const float F[12], const float l[3], float w[3])
{
    for (int r = 0; r < 3; ++r) { w[r] = F[r * 4] * l[0] + F[r * 4 + 1] * l[1] + F[r * 4 + 2] * l[2] + F[r * 4 + 3]; }
}

// The knee bone (the thighs' leg direction), looked up once per body.
void Calves(void* body)
{
    if (body == g_calfOf) { return; }
    g_calfOf = body;
    static const char* const kL[] = { "l_calf", "l_knee", "l_shin", "l_lowerleg" };
    static const char* const kR[] = { "r_calf", "r_knee", "r_shin", "r_lowerleg" };
    const uintptr_t b = reinterpret_cast<uintptr_t>(body);
    g_calf[0] = g_calf[1] = -1;
    const char* nm[2] = { "none", "none" };
    for (int k = 0; k < 4 && (g_calf[0] < 0 || g_calf[1] < 0); ++k) {
        if (g_calf[0] < 0 && (g_calf[0] = BowItemElemId(b, kL[k])) >= 0) { nm[0] = kL[k]; }
        if (g_calf[1] < 0 && (g_calf[1] = BowItemElemId(b, kR[k])) >= 0) { nm[1] = kR[k]; }
    }
    g_legOk[0] = g_legOk[1] = false;
    LOG("[WEAPON-SLOT] body %p knee bones: left %s (%d), right %s (%d)", body, nm[0], g_calf[0], nm[1], g_calf[1]);
}
// The thigh's knee direction in its frame (fixed in the bone, so measured once per body).
void LegLocal(void* body, int t, const float F[12])
{
    if (g_legOk[t]) { return; }
    float C[12], leg[3] = {};
    if (g_calf[t] >= 0 && ElemW(body, g_calf[t], C)) {
        const float w[3] = { C[3], C[7], C[11] };
        ToLocal(F, w, leg);
    } else {
        float Fc[12];
        if (!WFrame(body, 0, Fc)) { return; }
        const float down[3] = { F[3] - Fc[1], F[7] - Fc[5], F[11] - Fc[9] };   // the body's down from the thigh
        ToLocal(F, down, leg);
    }
    Norm3(leg);
    for (int k = 0; k < 3; ++k) { g_legLocal[t][k] = leg[k]; }
    g_legOk[t] = true;
}

// The default centres: the shoulders behind and above the shoulder (an over-the-shoulder reach); the thighs on the outside of the
// thigh, a fifth of the way to the knee.
bool WDefault(void* body, int i, const float F[12], float out[3])
{
    if (i < 2) {
        out[0] = i == 0 ? -0.13f : 0.13f; out[1] = 0.22f; out[2] = -0.10f;
        return true;
    }
    float Fc[12];
    if (!WFrame(body, 0, Fc)) { return false; }
    const int t = i - 2;
    LegLocal(body, t, F);
    float legW[3];
    for (int r = 0; r < 3; ++r) { legW[r] = F[r * 4] * g_legLocal[t][0] + F[r * 4 + 1] * g_legLocal[t][1] + F[r * 4 + 2] * g_legLocal[t][2]; }
    float len = 0.40f, C[12];
    if (g_calf[t] >= 0 && ElemW(body, g_calf[t], C)) {
        const float d[3] = { C[3] - F[3], C[7] - F[7], C[11] - F[11] };
        len = std::sqrt(Dot3(d, d));
    }
    const float along = len * 0.45f < 0.22f ? len * 0.45f : 0.22f;
    const float side = i == 2 ? -1.0f : 1.0f;
    float w[3];
    for (int r = 0; r < 3; ++r) { w[r] = F[r * 4 + 3] + legW[r] * along + Fc[r * 4] * side * 0.10f + Fc[r * 4 + 2] * 0.03f; }
    ToLocal(F, w, out);
    return true;
}

// THE LIMIT - a slot stays on the body: the shoulders in a box around the upper back and shoulders and out of the head; the thighs
// within 45 cm of the hip joint.
bool WLimit(int i, float p[3])
{
    bool moved = false;
    auto clampv = [&](float& v, float lo, float hi) { if (v < lo) { v = lo; moved = true; } if (v > hi) { v = hi; moved = true; } };
    if (i < 2) {
        clampv(p[0], -0.35f, 0.35f);
        clampv(p[1], -0.05f, 0.42f);
        clampv(p[2], -0.32f, 0.15f);
        const float c[3] = { 0.0f, 0.38f, 0.04f }, r = 0.13f;   // the head
        float d[3] = { p[0] - c[0], p[1] - c[1], p[2] - c[2] };
        const float n = std::sqrt(Dot3(d, d));
        if (n < r) {
            if (n < 1e-4f) { d[0] = 0; d[1] = 0; d[2] = -1; } else { for (float& v : d) { v /= n; } }
            for (int k = 0; k < 3; ++k) { p[k] = c[k] + d[k] * r; }
            moved = true;
        }
    } else {
        const float n = std::sqrt(Dot3(p, p));
        if (n > 0.45f) { for (int k = 0; k < 3; ++k) { p[k] *= 0.45f / n; } moved = true; }
        else if (n < 0.05f && n > 1e-4f) { for (int k = 0; k < 3; ++k) { p[k] *= 0.05f / n; } moved = true; }
    }
    return moved;
}

bool WPos(void* body, int i, const float F[12], float p[3])
{
    int va = -1, vb = -1;
    if (weaponholster::VestSlotsOf(i, &va, &vb)) {   // test 33: on the vest's own spot(s) - moved with them in HOLSTER EDIT
        float a[3], b[3];
        SlotOff(va, a);
        if (vb >= 0) { SlotOff(vb, b); } else { memcpy(b, a, sizeof(b)); }
        for (int k = 0; k < 3; ++k) { p[k] = 0.5f * (a[k] + b[k]); }
        return true;
    }
    float* s = WeaponSlotPos[i];
    if (s[0] == 0.0f && s[1] == 0.0f && s[2] == 0.0f) {
        if (!WDefault(body, i, F, p)) { return false; }
        WLimit(i, p);
        for (int k = 0; k < 3; ++k) { s[k] = p[k]; }
        LOG("[WEAPON-SLOT] %s: default centre %.3f %.3f %.3f in its frame", kWName[i], p[0], p[1], p[2]);
        return true;
    }
    for (int k = 0; k < 3; ++k) { p[k] = s[k]; }
    WLimit(i, p);
    return true;
}

// The rotation turning unit a onto unit t (Rodrigues; 180 degrees about a perpendicular when they are opposite).
void RotBetween(const float a[3], const float t[3], float R[9])
{
    const float c = Dot3(a, t);
    if (c < -0.9999f) {
        float p[3] = { 1, 0, 0 };
        if (std::fabs(a[0]) > 0.9f) { p[0] = 0; p[1] = 1; }
        float x[3];
        Cross3(a, p, x);
        Norm3(x);
        for (int r = 0; r < 3; ++r) { for (int k = 0; k < 3; ++k) { R[r * 3 + k] = 2.0f * x[r] * x[k] - (r == k ? 1.0f : 0.0f); } }
        return;
    }
    float v[3];
    Cross3(a, t, v);
    const float K[9] = { 0, -v[2], v[1], v[2], 0, -v[0], -v[1], v[0], 0 };
    const float f = 1.0f / (1.0f + c);
    for (int r = 0; r < 3; ++r) {
        for (int k = 0; k < 3; ++k) {
            float kk = 0.0f;
            for (int j = 0; j < 3; ++j) { kk += K[r * 3 + j] * K[j * 3 + k]; }
            R[r * 3 + k] = (r == k ? 1.0f : 0.0f) + K[r * 3 + k] + kk * f;
        }
    }
}
// Where the blade / barrel should point in the slot's frame: the shoulders down the back (down and a little behind), the thighs
// toward the knee.
void HangTarget(int i, float t[3])
{
    if (i < 2) { t[0] = 0.0f; t[1] = -1.0f; t[2] = -0.3f; Norm3(t); return; }
    // test 33: the chest pistol hangs muzzle down, tipped toward its own side (a cross-draw grip toward the middle); the belt muzzle down
    if (i == weaponholster::kChestLeft || i == weaponholster::kChestRight) {
        t[0] = i == weaponholster::kChestLeft ? -0.35f : 0.35f; t[1] = -1.0f; t[2] = 0.0f; Norm3(t); return;
    }
    if (i >= weaponholster::kBodySlots) { t[0] = 0.0f; t[1] = -1.0f; t[2] = 0.0f; return; }
    for (int k = 0; k < 3; ++k) { t[k] = g_legLocal[i - 2][k]; }
}

// The slot's marker relation on its bone (upright in the frame, at the centre).
bool MarkerRel(void* body, int i, float rel[12])
{
    float F[12], p[3], B[12], Bi[12];
    if (!WFrame(body, i, F) || !WPos(body, i, F, p) || !ElemW(body, WBone(i), B) || !Inv34(B, Bi)) { return false; }
    float W[12];
    float c[3];
    ToWorld(F, p, c);
    memcpy(W, F, sizeof(W));
    W[3] = c[0]; W[7] = c[1]; W[11] = c[2];
    Mul34(Bi, W, rel);
    return true;
}

// The quiver's pose (test vest-23, Jay: the arrows "clipping through my head ... vertical, slightly slanted, on the back"): the arrow mesh's
// long axis (quiver_axis: 0 X, 1 Y, 2 Z - [UNKNOWN] which, 2 the guess: the arrow_pose line of fire is +Z) runs DOWN the back slanted
// toward the other hip, its tip down; the fletching sits behind the shoulder, out of the head.
bool QuiverRel(void* body, int i, float rel[12])
{
    float F[12], p[3], B[12], Bi[12];
    if (!WFrame(body, i, F) || !WPos(body, i, F, p) || !ElemW(body, WBone(i), B) || !Inv34(B, Bi)) { return false; }
    const float side = i == 0 ? 1.0f : -1.0f;
    float t[3] = { side * BowBackSlant, -1.0f, -0.12f };   // the tip's way
    Norm3(t);
    if (QuiverFlip) { for (float& v : t) { v = -v; } }
    float n[3] = { 0.0f, 0.0f, -1.0f };
    const float nt = Dot3(n, t);
    for (int k = 0; k < 3; ++k) { n[k] -= nt * t[k]; }
    Norm3(n);
    const int L = QuiverAxis < 0 || QuiverAxis > 2 ? 2 : QuiverAxis, N = (L + 2) % 3, O = (L + 1) % 3;
    float col[3][3];
    for (int k = 0; k < 3; ++k) { col[L][k] = t[k]; col[N][k] = n[k]; }
    Cross3(col[(O + 1) % 3], col[(O + 2) % 3], col[O]);
    float Rl[12];   // in the frame
    for (int r = 0; r < 3; ++r) { for (int c = 0; c < 3; ++c) { Rl[r * 4 + c] = col[c][r]; } }
    // centre: from the slot, toward the spine, down the back and out from it - half an arrow below the shoulder
    Rl[3] = p[0] + side * 0.05f; Rl[7] = p[1] - QuiverDrop; Rl[11] = p[2] - 0.07f;
    float W[12];
    Mul34(F, Rl, W);
    Mul34(Bi, W, rel);
    return true;
}

// The quiver (test vest-21): shown on the right-shoulder body slot (1) while the LEFT hand holds a bow (type 35) or a crossbow (37) -
// where the bow takes its arrows (bownock HandInShoulder). Its own model (an arrow, a bolt for the crossbow); made again on a change.
void ShowQuiver(void* body, uintptr_t player)
{
    // test vest-22: the quiver's shoulder follows the bow's hand (fistswap's claim): the bow's type from whichever hand holds it
    const int qs = FistSwapQuiverSlot();
    int lt = -1;
    FistSwapHeldItem(player, qs == 0 ? 0 : 1, &lt);
    const bool bow = qs >= 0 && (lt == 35 || lt == 37);
    Marker& m = g_quiver;
    const char* mesh = lt == 37 ? "dlc_wn_crossbow_bolt_a.msh" : "weapon_arrow_a.msh";
    if (!bow) {
        if (m.shown && m.vis.object && PromptModelAlive(m.vis)) { PromptModelSetVisible(m.vis, false); }
        m.shown = false;
        return;
    }
    if (m.vis.object && (!PromptModelAlive(m.vis) || strcmp(g_quiverMesh, mesh) != 0)) {
        if (PromptModelAlive(m.vis)) { PromptModelSetVisible(m.vis, false); }
        HandCarryForget(m.carry, "quiver model changed");
        m = Marker{};
    }
    if (!m.vis.object) {
        if (!PromptModelCreate(reinterpret_cast<void*>(player), mesh, m.vis)) { return; }
        strncpy_s(g_quiverMesh, mesh, _TRUNCATE);
        LOG("[QUIVER] %s held: the quiver (%s) shown on the %s shoulder slot", lt == 37 ? "a crossbow" : "a bow", mesh,
            qs == 0 ? "LEFT" : "RIGHT");
    }
    float rel[12];
    static int s_qsWas = -1;
    if (m.carry.active && qs != s_qsWas) { HandCarryForget(m.carry, "quiver moved shoulders"); }   // re-taken on the new bone
    s_qsWas = qs;
    if (!QuiverRel(body, qs, rel)) { return; }
    if (!m.carry.active) {
        void* copy = static_cast<char*>(m.vis.object) - 40;
        if (!HandCarryTakeWorld(m.carry, copy, body, WBone(qs), rel)) { return; }
    } else {
        HandCarrySetWorldLocal(m.carry, rel);
    }
    if (!m.shown) { m.shown = PromptModelSetVisible(m.vis, true); }
}

void ShowWMarker(int i, void* body, uintptr_t player, bool want)
{
    Marker& m = g_wMarker[i];
    if (!want) {
        if (m.shown && m.vis.object && PromptModelAlive(m.vis)) { PromptModelSetVisible(m.vis, false); }
        m.shown = false;
        return;
    }
    if (m.vis.object && !PromptModelAlive(m.vis)) { m.vis = {}; HandCarryForget(m.carry, "weapon slot marker gone"); }
    if (!m.vis.object && !PromptModelCreate(reinterpret_cast<void*>(player), "bandage_roll_b.msh", m.vis)) { return; }
    float rel[12];
    if (!MarkerRel(body, i, rel)) { return; }
    if (!m.carry.active) {
        void* copy = static_cast<char*>(m.vis.object) - 40;
        if (!HandCarryTakeWorld(m.carry, copy, body, WBone(i), rel)) { return; }
    } else {
        HandCarrySetWorldLocal(m.carry, rel);
    }
    if (!m.shown) { m.shown = PromptModelSetVisible(m.vis, true); }
}

}  // namespace

long WeaponSlotVersion() { return InterlockedCompareExchange(&g_wVersion, 0, 0); }

bool WeaponSlotDistances(int hand, float d[8])
{
    const int h = hand ? 1 : 0;
    const bool fresh = GetTickCount64() - static_cast<ULONGLONG>(InterlockedCompareExchange64(&g_wDistMs, 0, 0)) <= 250;
    for (int i = 0; i < weaponholster::kSlots; ++i) { d[i] = fresh ? g_wDistV[h][i] : -1.0f; }
    return fresh;
}

bool WeaponSlotHangAt(int i, void* body, uintptr_t model, int hand, int itemType)
{
    if (i < 0 || i >= weaponholster::kSlots) { return false; }
    Hang& hg = g_hang[i];
    hg = Hang{};
    if (!body || !Bones(body)) { return false; }
    BodyAxes(body);
    Calves(body);
    float F[12], Hraw[12], H[12], Hi[12], Fi[12];
    if (!WFrame(body, i, F) || !ElemW(body, g_holder[hand ? 1 : 0], Hraw)) { return false; }
    if (i == 2 || i == 3) { LegLocal(body, i - 2, F); }
    Ortho(Hraw, H);
    if (!Inv34(H, Hi) || !Inv34(F, Fi)) { return false; }
    // The weapon model relative to the hand: its root element's world (logged; identity when unreadable or implausible).
    float Mraw[12], M[12];
    bool mOk = model && BowItemElemWorld(model, 0, Mraw);
    if (mOk) {
        Ortho(Mraw, M);
        Mul34(Hi, M, hg.mhm);
        const float off = std::sqrt(hg.mhm[3] * hg.mhm[3] + hg.mhm[7] * hg.mhm[7] + hg.mhm[11] * hg.mhm[11]);
        if (!(off < 0.5f)) { mOk = false; }
    }
    if (!mOk) {
        static const float kI[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
        memcpy(hg.mhm, kI, sizeof(kI));
    }
    float HL[12];
    Mul34(Fi, H, HL);   // the hand's axes in the slot frame
    // ON THE BACK (test vest-23). Jay after test 22: the shouldered bow "is sitting horizontally, clipping through my head ... We need
    // those to line up with the skeleton, so that the bow and arrows are both vertical, slightly slanted, on the back"; then: rifles and
    // shotguns "were also horizontal on the shoulder holsters ... adjust this feature so that all weapons follow the skeleton ... any
    // model of this category mounts to the shoulder holster appropriately". ONE rule for every item on a SHOULDER slot, keyed only by
    // its ItemType category (what a modded weapon must declare) and the standard elements every weapon mesh carries:
    //  - its LONG LINE is MEASURED in the hand: hand (holder) -> the blade's tip (DTrailStart1) for melee, -> the muzzle / bolt / arrow
    //    point (the barrel helper) for guns and crossbows; a bow's riser is holder +Y (its arrow point sits at the grip). No element
    //    (or under 10 cm): holder +Y for melee, +Z for the rest.
    //  - that line runs down the back, slanted toward the other hip (bow_back_slant): a blade TIP DOWN (the handle at the shoulder, to
    //    draw it), a gun / crossbow MUZZLE UP (slung), a bow as it was held.
    //  - its flat side (holder X - across the palm: a gun's side, a blade's face, a bow's plane normal; a crossbow's limbs lie flat, so
    //    holder Y) faces out of the back.
    //  - the grip drops below the shoulder slot by the category (a gun's by its length, so a long rifle's grip sits mid-back).
    if (i < 2) {
        const bool isMelee = itemType >= 10 && itemType <= 17, isBow = itemType == 35, isXbow = itemType == 37;
        // the measured long line, in the holder frame
        float u[3] = { 0.0f, isMelee || isBow ? 1.0f : 0.0f, isMelee || isBow ? 0.0f : 1.0f };
        float len = 0.0f;
        const char* how = isBow ? "a bow: holder +Y" : "fallback axis";
        if (!isBow) {
            float E[12];
            uintptr_t it = 0;
            int id = -1;
            const char* why = "?";
            const int hh = hand ? 1 : 0;
            const bool got = isMelee ? HeldItemElementWorld(hh, "DTrailStart1", E, &it, &id, &why)
                                     : HeldItemBarrelHelper(hh, E, &it, &id, nullptr, nullptr, &why);
            // M1: the held item's elements now read as DRAWN; H and the model's root above are the engine's own, so this point is too.
            if (got && it && BowItemElemWorld(it, id, E)) {
                const float d[3] = { E[3] - H[3], E[7] - H[7], E[11] - H[11] };
                float l[3];
                for (int c = 0; c < 3; ++c) { l[c] = H[c] * d[0] + H[4 + c] * d[1] + H[8 + c] * d[2]; }   // H^T d
                len = std::sqrt(Dot3(l, l));
                if (len > 0.10f && len < 2.0f) {
                    for (int k = 0; k < 3; ++k) { u[k] = l[k] / len; }
                    how = isMelee ? "measured: hand -> blade tip" : "measured: hand -> muzzle";
                } else {
                    len = 0.0f;
                }
            }
        }
        // the holder-frame basis: u, the flat-side normal (holder X, or Y for a crossbow) off u, and their cross
        float nh[3] = { isXbow ? 0.0f : 1.0f, isXbow ? 1.0f : 0.0f, 0.0f };
        {
            const float du = Dot3(nh, u);
            for (int k = 0; k < 3; ++k) { nh[k] -= du * u[k]; }
            if (std::sqrt(Dot3(nh, nh)) < 0.2f) { nh[0] = 0.0f; nh[1] = 0.0f; nh[2] = 1.0f; const float d2 = Dot3(nh, u); for (int k = 0; k < 3; ++k) { nh[k] -= d2 * u[k]; } }
            Norm3(nh);
        }
        float wh[3];
        Cross3(u, nh, wh);
        // the frame targets
        const float side = i == 0 ? 1.0f : -1.0f;   // the left shoulder's item runs down toward the right hip
        float t[3] = { side * BowBackSlant, -1.0f, -0.12f };
        Norm3(t);
        float sL = 1.0f;
        if (isBow) {
            float al[3];
            for (int r = 0; r < 3; ++r) { al[r] = HL[r * 4] * u[0] + HL[r * 4 + 1] * u[1] + HL[r * 4 + 2] * u[2]; }
            sL = Dot3(al, t) < 0.0f ? -1.0f : 1.0f;   // a bow keeps whichever end was up as held
        } else if (!isMelee) {
            sL = -1.0f;                                // a gun / crossbow: muzzle up
        }
        float tl[3];
        for (int k = 0; k < 3; ++k) { tl[k] = sL * t[k]; }
        float n[3] = { 0.0f, 0.0f, -1.0f };            // out of the back
        const float nt = Dot3(n, tl);
        for (int k = 0; k < 3; ++k) { n[k] -= nt * tl[k]; }
        Norm3(n);
        // keep the face that was outward as held (which side of the gun / blade shows)
        float nNow[3];
        for (int r = 0; r < 3; ++r) { nNow[r] = HL[r * 4] * nh[0] + HL[r * 4 + 1] * nh[1] + HL[r * 4 + 2] * nh[2]; }
        if (Dot3(nNow, n) < 0.0f) { for (float& v : n) { v = -v; } }
        float tw[3];
        Cross3(tl, n, tw);
        // rot = Bt * Bh^T: holder-local u -> tl, nh -> n, wh -> tw
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) { hg.rot[r * 3 + c] = tl[r] * u[c] + n[r] * nh[c] + tw[r] * wh[c]; }
        }
        float drop = isBow ? BowBackDrop : isMelee ? 0.02f : (len > 0.0f ? std::fmin(std::fmax(len * 0.45f - 0.05f, 0.05f), 0.35f) : 0.20f);
        hg.dp[0] = side * 0.06f; hg.dp[1] = -drop; hg.dp[2] = -0.06f;   // toward the spine, down, out from the back
        hg.ok = true;
        LOG("[WEAPON-SLOT] %s HANG: item type %d (%s) ON THE BACK: long line %s (%.2f %.2f %.2f in the hand, %.2f m) -> %s along %.2f %.2f "
            "%.2f (slant %.2f), flat side out of the back, grip %.2f m below the slot", kWName[i], itemType,
            isBow ? "bow" : isXbow ? "crossbow" : isMelee ? "melee" : "gun", how, u[0], u[1], u[2], len,
            isMelee ? "tip down" : isBow ? "as held" : "muzzle up", tl[0], tl[1], tl[2], BowBackSlant, drop);
        return true;
    }
    const bool melee = itemType >= 10 && itemType <= 17;
    float a[3] = { HL[melee ? 1 : 2], HL[melee ? 5 : 6], HL[melee ? 9 : 10] };
    Norm3(a);
    float t[3], R[9];
    HangTarget(i, t);
    RotBetween(a, t, R);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) { hg.rot[r * 3 + c] = R[r * 3] * HL[c] + R[r * 3 + 1] * HL[4 + c] + R[r * 3 + 2] * HL[8 + c]; }
    }
    hg.ok = true;
    LOG("[WEAPON-SLOT] %s HANG: item type %d (%s - the %s axis), as held it pointed %.2f %.2f %.2f, turned %.0f deg to hang %.2f %.2f "
        "%.2f (frame axes); model offset from the hand %s (%.3f %.3f %.3f)", kWName[i], itemType, melee ? "melee" : "not melee",
        melee ? "holder +Y" : "holder +Z", a[0], a[1], a[2], std::acos(Dot3(a, t) > 1.0f ? 1.0f : (Dot3(a, t) < -1.0f ? -1.0f : Dot3(a, t))) * 57.29578f,
        t[0], t[1], t[2], mOk ? "read" : "NOT read - identity", hg.mhm[3], hg.mhm[7], hg.mhm[11]);
    return true;
}

bool WeaponSlotHangGet(int i, float v[24])
{
    memset(v, 0, 24 * sizeof(float));
    if (i < 0 || i >= weaponholster::kSlots || !g_hang[i].ok) { return false; }
    memcpy(v, g_hang[i].rot, sizeof(g_hang[i].rot));
    memcpy(v + 9, g_hang[i].mhm, sizeof(g_hang[i].mhm));
    memcpy(v + 21, g_hang[i].dp, sizeof(g_hang[i].dp));
    return true;
}
void WeaponSlotHangSet(int i, const float v[24])
{
    if (i < 0 || i >= weaponholster::kSlots) { return; }
    Hang& h = g_hang[i];
    memcpy(h.rot, v, sizeof(h.rot));
    memcpy(h.mhm, v + 9, sizeof(h.mhm));
    memcpy(h.dp, v + 21, sizeof(h.dp));
    h.ok = true;
}

bool WeaponSlotRel(int i, void* body, int* bone, float rel[12])
{
    if (i < 0 || i >= weaponholster::kSlots || !body || !Bones(body)) { return false; }
    BodyAxes(body);
    Calves(body);
    float F[12], p[3], B[12], Bi[12];
    if (!WFrame(body, i, F) || !WPos(body, i, F, p) || !ElemW(body, WBone(i), B) || !Inv34(B, Bi)) { return false; }
    if (i == 2 || i == 3) { LegLocal(body, i - 2, F); }
    const Hang& hg = g_hang[i];
    float rot[9], mhm[12];
    if (hg.ok) {
        memcpy(rot, hg.rot, sizeof(rot));
        memcpy(mhm, hg.mhm, sizeof(mhm));
    } else {   // the default: the holder's +Y down the hang, its +X across the frame's right
        float y[3], x[3] = { 1, 0, 0 }, z[3];
        HangTarget(i, y);
        const float d = Dot3(x, y);
        for (int k = 0; k < 3; ++k) { x[k] -= d * y[k]; }
        Norm3(x);
        Cross3(x, y, z);
        for (int r = 0; r < 3; ++r) { rot[r * 3] = x[r]; rot[r * 3 + 1] = y[r]; rot[r * 3 + 2] = z[r]; }
        static const float kI[12] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
        memcpy(mhm, kI, sizeof(kI));
    }
    if (hg.ok) { for (int k = 0; k < 3; ++k) { p[k] += hg.dp[k]; } }
    const float HL[12] = { rot[0], rot[1], rot[2], p[0], rot[3], rot[4], rot[5], p[1], rot[6], rot[7], rot[8], p[2] };
    float W1[12], W[12];
    Mul34(F, HL, W1);
    Mul34(W1, mhm, W);
    if (Det3(W) < 0.0f) { W[0] = -W[0]; W[4] = -W[4]; W[8] = -W[8]; }   // never a mirrored model (a left-handed frame)
    Mul34(Bi, W, rel);
    *bone = WBone(i);
    return true;
}

void BodyHolsterTick(uintptr_t player, void* vis)
{
    (void)vis;
    static bool on = false;
    if (!WeaponHolsterExperimental || !player) {
        if (on) {
            for (int i = 0; i < weaponholster::kBodySlots; ++i) { if (g_wMarker[i].shown) { PromptModelSetVisible(g_wMarker[i].vis, false); g_wMarker[i].shown = false; } }
            for (int h = 0; h < 2; ++h) { InterlockedExchange(&g_wDragV[h], -1); InterlockedExchange(&g_wNearV[h], -1); }
            on = false;
        }
        return;
    }
    on = true;
    void* level = nullptr;
    if (!PromptModelPlayerLevel(reinterpret_cast<void*>(player), &level)) { return; }
    if (player != g_wPlayer || level != g_wLevel) {
        for (Marker& m : g_wMarker) { if (m.carry.active) { HandCarryForget(m.carry, "weapon slot player or level changed"); } m = Marker{}; }
        if (g_quiver.carry.active) { HandCarryForget(g_quiver.carry, "quiver: player or level changed"); }
        g_quiver = Marker{};
        g_wPlayer = player;
        g_wLevel = level;
        InterlockedIncrement(&g_wVersion);
    }
    void* body = const_cast<void*>(BoneProbeCapturedModel());
    if (!body || !Bones(body)) { return; }
    BodyAxes(body);
    Calves(body);
    const ULONGLONG now = GetTickCount64();
    constexpr int kW = weaponholster::kSlots;
    float F[kW][12], c[kW][3];
    bool ok[kW] = {};
    for (int i = 0; i < kW; ++i) {
        float p[3];
        ok[i] = WFrame(body, i, F[i]) && WPos(body, i, F[i], p);
        if (ok[i]) { ToWorld(F[i], p, c[i]); }
    }
    // the slots moved (a drag, a settings change) -> the stored models follow
    {
        static float last[4][3] = {};
        if (memcmp(last, WeaponSlotPos, sizeof(last)) != 0) { memcpy(last, WeaponSlotPos, sizeof(last)); InterlockedIncrement(&g_wVersion); }
    }
    float hp[2][3];
    bool hOk[2] = {};
    for (int h = 0; h < 2; ++h) {
        float H[12];
        hOk[h] = ElemW(body, g_holder[h], H);
        if (hOk[h]) { hp[h][0] = H[3]; hp[h][1] = H[7]; hp[h][2] = H[11]; }
        int nearI = -1;
        float nd = 1e9f;
        for (int i = 0; i < kW; ++i) {
            float d = -1.0f;
            if (ok[i] && hOk[h]) {
                const float v[3] = { hp[h][0] - c[i][0], hp[h][1] - c[i][1], hp[h][2] - c[i][2] };
                d = std::sqrt(Dot3(v, v));
                // the editor's "near" is the hand-placed slots only (4..7 move with their vest spots, in the vest's editor)
                if (i < weaponholster::kBodySlots && d <= WeaponHolsterTuning[i][9] * 1.4f && d < nd) { nd = d; nearI = i; }
            }
            g_wDistV[h][i] = d;
        }
        InterlockedExchange(&g_wNearV[h], nearI);
    }
    InterlockedExchange64(&g_wDistMs, static_cast<LONG64>(now));

    // HOLSTER EDIT (weapon part): grip a weapon slot (its weapon, or the marker of an empty one) and drag it; the limit keeps it on
    // the body. Runs before the vest editor, which yields a press nearer a weapon slot.
    static bool down[2] = {};
    static float grabOff[2][3] = {};
    static ULONGLONG tickAt[2] = {};
    for (int h = 0; h < 2; ++h) {
        const bool was = down[h];
        down[h] = was ? Squeeze(h) >= 0.35f : Squeeze(h) >= 0.5f;
        if (!HolsterEditMode) { InterlockedExchange(&g_wDragV[h], -1); continue; }
        int drag = static_cast<int>(g_wDragV[h]);
        if (drag < 0) {
            const int n = static_cast<int>(g_wNearV[h]);
            const bool vestNearer = VestEnable && g_nearV[h] >= 0 && g_nearDistV[h] >= 0.0f && n >= 0 && g_nearDistV[h] <= g_wDistV[h][n] &&
                                    g_nearDistV[h] <= SlotReach(g_nearV[h]) * 1.4f;
            if (down[h] && !was && n >= 0 && hOk[h] && !vestNearer && InterlockedCompareExchange(&g_editDragV[h], 0, 0) < 0) {
                for (int k = 0; k < 3; ++k) { grabOff[h][k] = c[n][k] - hp[h][k]; }
                InterlockedExchange(&g_wDragV[h], n);
                tickAt[h] = now;
                Pulse(h, 0.7f, 40);
                LOG("[WEAPON-SLOT] HOLSTER EDIT: %s hand GRABBED the %s slot (%.3f %.3f %.3f in its frame)", h ? "LEFT" : "RIGHT", kWName[n],
                    WeaponSlotPos[n][0], WeaponSlotPos[n][1], WeaponSlotPos[n][2]);
            }
        } else if (ok[drag] && hOk[h]) {
            const float w[3] = { hp[h][0] + grabOff[h][0], hp[h][1] + grabOff[h][1], hp[h][2] + grabOff[h][2] };
            float l[3];
            ToLocal(F[drag], w, l);
            const bool pushed = WLimit(drag, l);
            if (l[0] == 0.0f && l[1] == 0.0f && l[2] == 0.0f) { l[2] = -1e-4f; }   // all zero means "default"
            for (int k = 0; k < 3; ++k) { WeaponSlotPos[drag][k] = l[k]; }
            if (now - tickAt[h] >= 200) { tickAt[h] = now; Pulse(h, pushed ? 0.35f : 0.1f, pushed ? 15 : 8); }
            if (!down[h]) {
                InterlockedExchange(&g_wDragV[h], -1);
                Pulse(h, 0.6f, 40);
                LOG("[WEAPON-SLOT] HOLSTER EDIT: %s hand SET the %s slot at %.3f %.3f %.3f in its frame%s", h ? "LEFT" : "RIGHT", kWName[drag],
                    l[0], l[1], l[2], pushed ? " - kept on the body (the limit moved it)" : "");
            }
        }
    }
    // Markers on the EMPTY weapon slots: always while editing; with "Show holsters" on, while a hand is within 35 cm (look over the
    // shoulder and see the slot).
    for (int i = 0; i < weaponholster::kBodySlots; ++i) {
        bool want = false;
        if (ok[i] && !WeaponSlotOccupied(i)) {
            if (HolsterEditMode) { want = true; }
            else if (HolsterRings) {
                for (int h = 0; h < 2; ++h) { if (g_wDistV[h][i] >= 0.0f && g_wDistV[h][i] < 0.35f) { want = true; } }
            }
        }
        ShowWMarker(i, body, player, want);
    }
    ShowQuiver(body, player);
}

}  // namespace dlvr
